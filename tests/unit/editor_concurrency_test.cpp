#include <glyphometry/editor.h>

#include <atomic>
#include <cstring>
#include <iostream>
#include <latch>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {
using Outline = std::unique_ptr<gm_outline_t, decltype(&gm_outline_free)>;
using Editor = std::unique_ptr<gm_editor_t, decltype(&gm_editor_free)>;
using Preview = std::unique_ptr<gm_preview_t, decltype(&gm_preview_free)>;

void require(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}

Outline triangle(double height) {
    Outline p(gm_outline_new(1000), gm_outline_free);
    require(p && gm_outline_move_to(p.get(), 0, 0) && gm_outline_line_to(p.get(), 100, 0) &&
            gm_outline_line_to(p.get(), 0, height) && gm_outline_close(p.get()), "triangle");
    return p;
}

double area(const gm_outline_t *o) {
    double value;
    require(gm_outline_area(o, &value), "area");
    return value;
}

struct Gate {
    std::latch entered{1}, resume{1};
};

int pause_edit(const gm_host_v1_t *api, const gm_job_v1_t *job) {
    auto &gate = **static_cast<Gate *const *>(job->options);
    gate.entered.count_down();
    gate.resume.wait();
    return api->stage(job->run, 0, job->masters[0]);
}

constexpr gm_plugin_v1_t delayed{GM_PLUGIN_ABI_V1, sizeof(gm_plugin_v1_t), "test.delay", "Delay",
                                 GM_PLUGIN_EDIT, pause_edit};

// The UI can replace the glyph while a worker holds the old snapshot.
// A cancellation from that same UI thread must also reach the worker.
void in_flight(bool cancel) {
    auto a = triangle(100), b = triangle(200);
    const gm_outline_t *first = a.get(), *second = b.get();
    Editor editor(gm_editor_new(&first, 1, 2), gm_editor_free);
    std::unique_ptr<gm_cancel_t, decltype(&gm_cancel_free)> token(gm_cancel_new(), gm_cancel_free);
    require(editor && token, "editor and token");
    Gate gate;
    Preview result(nullptr, gm_preview_free);
    bool cancellation_seen = false;
    std::jthread worker([&] {
        auto *pointer = &gate;
        result.reset(gm_editor_preview(editor.get(), &delayed, &pointer, sizeof pointer, token.get()));
        cancellation_seen = std::string_view(gm_last_error()).find("cancel") != std::string_view::npos;
    });
    gate.entered.wait();
    const int updated = gm_editor_replace(editor.get(), 1, &second, 1);
    if (cancel)
        gm_cancel_request(token.get());
    gate.resume.count_down();
    worker.join();
    require(updated && gm_editor_revision(editor.get()) == 2, "nonblocking replace");
    require(!gm_editor_replace(editor.get(), 1, &first, 1), "rejected stale host update");
    if (cancel) {
        require(!result && cancellation_seen, "worker cancellation");
    } else {
        require(result && gm_preview_revision(result.get()) == 1, "captured revision");
        require(area(gm_preview_after(result.get(), 0)) == 5000, "old snapshot intact");
        require(!gm_editor_commit(editor.get(), result.get()), "stale worker edit");
    }
    uint64_t revision = 0;
    Outline current(gm_editor_copy(editor.get(), 0, &revision), gm_outline_free);
    require(current && revision == 2 && area(current.get()) == 10000, "new drawing intact");
    require(gm_editor_undo(editor.get(), 2), "undo host replacement");
    if (result)
        require(!gm_editor_commit(editor.get(), result.get()), "same snapshot, different revision");
}

void race() {
    auto a = triangle(32);
    const gm_outline_t *input = a.get();
    Editor editor(gm_editor_new(&input, 1, 2), gm_editor_free);
    Gate gate;
    auto *pointer = &gate;
    gate.resume.count_down();
    Preview proposal(gm_editor_preview(editor.get(), &delayed, &pointer, sizeof pointer, nullptr), gm_preview_free);
    require(proposal != nullptr, "race setup");
    std::atomic<unsigned> accepted{}, rejected{};
    std::latch start{8};
    std::vector<std::jthread> workers;
    for (int i = 0; i < 8; ++i)
        workers.emplace_back([&] {
            start.arrive_and_wait();
            if (gm_editor_commit(editor.get(), proposal.get()))
                ++accepted;
            else if (std::strstr(gm_last_error(), "stale"))
                ++rejected;
        });
    workers.clear();
    require(accepted == 1 && rejected == 7 && gm_editor_revision(editor.get()) == 2, "single publication");
    require(!*gm_last_error(), "worker errors stayed thread-local");
}

void audit() {
    auto a = triangle(100), b = triangle(-200);
    bool found = false;
    const auto observe = [](const gm_hazard_t *h, void *context) {
        if (std::strcmp(h->kind, "area_zero") == 0 && h->count == 1 && h->segment == SIZE_MAX) {
            const auto time = h->times[0];
            *static_cast<bool *>(context) = time.lower <= 1.0 / 3 && time.upper > 1.0 / 3;
        }
        return 1;
    };
    require(gm_interpolation_hazards(a.get(), b.get(), 64, observe, &found) && found, "area at one third");
    require(!gm_interpolation_hazards(a.get(), b.get(), 65, observe, &found), "refinement limit");
    require(!gm_interpolation_hazards(a.get(), b.get(), 12, nullptr, nullptr), "missing visitor");
    int visits = 0;
    const auto stop = [](const gm_hazard_t *, void *data) { ++*static_cast<int *>(data); return 0; };
    require(!gm_interpolation_hazards(a.get(), b.get(), 12, stop, &visits) && visits == 1, "stop visitor");
    auto throwing = delayed;
    throwing.run = [](const gm_host_v1_t *, const gm_job_v1_t *) -> int { throw std::runtime_error("plugin failure"); };
    const gm_outline_t *input = a.get();
    Editor editor(gm_editor_new(&input, 1, 1), gm_editor_free);
    require(!gm_editor_preview(editor.get(), &throwing, nullptr, 0, nullptr) &&
            std::string_view(gm_last_error()) == "plugin failure", "exception boundary");
}
} // namespace

int main() try {
    in_flight(true);
    in_flight(false);
    race();
    audit();
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
