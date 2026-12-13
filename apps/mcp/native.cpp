#include "design.hpp"
#include <glyphometry/studio.h>

#include <cstdio>
#include <mutex>

using namespace glyphometry::mcp;

struct gm_studio {
    Fonts fonts;
    Studio document{fonts};
    std::mutex mutex;
    std::optional<std::stop_source> active;
};

struct gm_reply {
    Report report;
    std::string json;
};

namespace {
thread_local char diagnostic[512]{};

template<class T, class F>
T guarded(F fn) noexcept {
    diagnostic[0] = '\0';
    try {
        return fn();
    } catch (const std::exception &e) {
        std::snprintf(diagnostic, sizeof(diagnostic), "%s", e.what());
    } catch (...) {
        std::snprintf(diagnostic, sizeof(diagnostic), "Unhandled design error");
    }
    return {};
}

struct ActiveCall {
    gm_studio &session;
    std::stop_token token;

    explicit ActiveCall(gm_studio &s) : session(s) {
        std::lock_guard lock(s.mutex);
        check(!s.active, "Studio is busy");
        token = s.active.emplace().get_token();
    }
    ~ActiveCall() {
        std::lock_guard lock(session.mutex);
        session.active.reset();
    }
};
}

extern "C" {
gm_studio_t *gm_studio_new(void) {
    return guarded<gm_studio_t *>([] { return new gm_studio; });
}

void gm_studio_free(gm_studio_t *s) { delete s; }
const char *gm_studio_error(void) { return diagnostic; }

int gm_studio_bind(gm_studio_t *s, const char *alias, const uint8_t *bytes, size_t size) {
    return guarded<int>([&] {
        check(s && alias && bytes && size && size <= 128u * 1024 * 1024, "Invalid font snapshot");
        std::lock_guard lock(s->mutex);
        check(!s->active, "Studio is busy");
        const std::string key(alias);
        check(!key.empty() && key.size() <= 48 && s->fonts.size() < 16 && !s->fonts.contains(key) &&
              key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos,
              "Invalid, excess or duplicate font alias");
        s->fonts.try_emplace(key, std::span<const uint8_t>(bytes, size));
        return 1;
    });
}

gm_reply_t *gm_studio_call(gm_studio_t *s, const char *request, size_t size) {
    return guarded<gm_reply_t *>([&] {
        check(s && request && size && size <= 1024 * 1024, "Expected a UTF-8 request up to 1 MiB");
        ActiveCall call(*s);
        j::parse_options options{};
        options.max_depth = 32;
        const auto parsed = j::parse(j::string_view(request, size), {}, options);
        const auto &args = object(parsed);
        fields(args, {"name", "arguments"});
        const auto tool = string(args.at("name"));
        const auto &input = object(args.at("arguments"));
        auto reply = std::make_unique<gm_reply>();
        if (tool == "list_tools") {
            fields(input, {});
            reply->report.fields["tools"] = catalogue();
        } else {
            reply->report = s->document.call(tool, input, call.token);
        }
        reply->json = j::serialize(reply->report.fields);
        return reply.release();
    });
}

void gm_studio_cancel(gm_studio_t *s) {
    if (!s)
        return;
    guarded<int>([&] {
        std::optional<std::stop_source> source;
        {
            std::lock_guard lock(s->mutex);
            source = s->active;
        }
        if (source)
            source->request_stop();
        return 1;
    });
}

const uint8_t *gm_reply_data(const gm_reply_t *reply, gm_artifact_t slot, size_t *size) {
    if (!size)
        return nullptr;
    *size = 0;
    if (!reply)
        return nullptr;
    const auto view = [&](const auto &v) -> const uint8_t * {
        *size = v.size();
        return v.empty() ? nullptr : reinterpret_cast<const uint8_t *>(v.data());
    };
    switch (slot) {
    case GM_FIELDS: return view(reply->json);
    case GM_MARKDOWN: return view(reply->report.markdown);
    case GM_TTF: return view(reply->report.ttf);
    case GM_UFOZ: return view(reply->report.ufo);
    case GM_PROJECT: return view(reply->report.project);
    case GM_PROOF_PNG: return view(reply->report.png);
    case GM_PROOF_SVG: return view(reply->report.svg);
    }
    return nullptr;
}

void gm_reply_free(gm_reply_t *reply) { delete reply; }
}
