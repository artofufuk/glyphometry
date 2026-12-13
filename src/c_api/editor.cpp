#include <glyphometry/editor.h>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/unsubdivide.hpp>
#include "internal.hpp"
#include "../support/comparison_limits.hpp"

#include <algorithm>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::binding;
using Masters = std::vector<gm_outline_t>;
using Snapshot = std::shared_ptr<const Masters>;
constexpr std::size_t max_masters = 256;
constexpr std::size_t max_history = 64;
constexpr std::size_t max_reports = 4096;
constexpr ComparisonLimits limits{.max_coordinate_bits = 2048};

void check(bool condition, const char *message) {
    if (!condition)
        throw std::invalid_argument(message);
}

std::size_t checked_length(const char *s, std::size_t limit) {
    if (s && *s)
        for (std::size_t i = 1; i <= limit; ++i)
            if (!s[i])
                return i;
    throw std::invalid_argument("missing, empty or oversized plugin string");
}

void validate(const gm_outline_t *input, const Outline &base, WorkStats &stats) {
    check(input && !input->open_contour, "expected a closed master drawing");
    const auto &o = input->outline;
    check(o.units_per_em == base.units_per_em && o.frame == base.frame, "incompatible units or coordinate frame");
    const detail::ComparisonBudget cost{limits, {}, stats};
    try {
        const auto count = cost.validate_input(o);
        check(count <= limits.max_certificate_pieces - stats.certificate_pieces, "too many segments across masters");
        stats.certificate_pieces += count;
    } catch (StopReason) {
        throw std::invalid_argument("invalid master or editor geometry limit exceeded");
    }
}

Snapshot snapshot(const gm_outline_t *const *inputs, std::size_t count) {
    check(inputs && count && count <= max_masters && inputs[0], "expected 1 to 256 master drawings");
    auto masters = std::make_shared<Masters>();
    masters->reserve(count);
    WorkStats stats;
    for (std::size_t i = 0; i < count; ++i) {
        validate(inputs[i], inputs[0]->outline, stats);
        masters->emplace_back(inputs[i]->outline);
    }
    return masters;
}

bool same_structure(const Outline &a, const Outline &b) {
    if (a.contours.size() != b.contours.size())
        return false;
    for (std::size_t i = 0; i < a.contours.size(); ++i) {
        const auto &x = a.contours[i], &y = b.contours[i];
        if (x.size() != y.size())
            return false;
        for (std::size_t j = 0; j < x.size(); ++j)
            if (x[j].size() != y[j].size())
                return false;
    }
    return true;
}

struct Message {
    std::string text;
    gm_finding_t finding;
    Message(const gm_finding_t &f, std::size_t size) : text(f.text, size), finding(f) {
        finding.text = text.c_str();
    }
};
} // namespace

struct gm_cancel {
    std::stop_source source;
};

struct gm_editor {
    mutable std::mutex mutex;
    Snapshot current;
    uint64_t revision = 1;
    std::vector<Snapshot> past, future;
    std::size_t capacity;

    gm_editor(Snapshot value, std::size_t history) : current(std::move(value)), capacity(history) {
        // Reserve both stacks up front. No allocation is needed to publish,
        // undo or redo a change while holding the document lock.
        past.reserve(history);
        future.reserve(history);
    }

    void require_revision(uint64_t expected) const {
        check(revision == expected, "stale editor revision");
        check(revision != UINT64_MAX, "editor revision exhausted");
    }

    void publish(Snapshot next) {
        if (capacity) {
            if (past.size() == capacity)
                past.erase(past.begin());
            past.push_back(std::move(current));
        }
        current = std::move(next);
        future.clear();
        ++revision;
    }

    void navigate(uint64_t expected, std::vector<Snapshot> &from, std::vector<Snapshot> &to) {
        const std::lock_guard lock(mutex);
        require_revision(expected);
        check(!from.empty(), "no history in this direction");
        to.push_back(std::move(current));
        current = std::move(from.back());
        from.pop_back();
        ++revision;
    }
};

struct gm_preview {
    Snapshot before, after;
    uint64_t revision{};
    // Stable addresses for finding.text, even when a short string lives inline.
    std::deque<Message> reports;
};

struct gm_run {
    gm_preview_t &preview;
    bool editable;
    std::stop_token stop;
    std::vector<std::optional<gm_outline_t>> staged;
    WorkStats stats{};
    char failure[512]{};

    gm_run(gm_preview_t &p, bool edit, std::stop_token token)
        : preview(p), editable(edit), stop(std::move(token)), staged(p.before->size()) {}

    void ready() const {
        check(!stop.stop_requested(), "plugin cancelled");
        if (*failure)
            throw std::runtime_error(failure);
    }

    void stage(std::size_t i, const gm_outline_t *value) {
        check(editable, "inspector cannot stage edits");
        check(i < staged.size() && !staged[i], "unknown or already staged master");
        validate(value, preview.before->front().outline, stats);
        staged[i].emplace(value->outline);
    }

    void finish() {
        if (std::none_of(staged.begin(), staged.end(), [](const auto &s) { return s.has_value(); }))
            return;
        auto drawings = std::make_shared<Masters>();
        drawings->reserve(staged.size());
        for (auto &master : staged) {
            check(master.has_value(), "plugin staged an incomplete set of masters");
            check(drawings->empty() || same_structure(drawings->front().outline, master->outline),
                  "staged masters have different topology");
            drawings->push_back(std::move(*master));
        }
        preview.after = std::move(drawings);
    }
};

namespace {
// A callback may be followed by successful API calls that clear the
// thread-local error. Keep the first failure on the invocation itself.
template <class Operation> int callback(gm_run_t *run, Operation operation, int error = 0) noexcept {
    const auto status = invoke<int>([&] {
        check(run, "missing plugin context");
        run->ready();
        return operation();
    });
    if (*last_error) {
        if (run && !*run->failure)
            std::memcpy(run->failure, last_error, sizeof last_error);
        return error;
    }
    return status;
}

int cancelled(const gm_run_t *run) noexcept { return !run || run->stop.stop_requested(); }

int report(gm_run_t *run, const gm_finding_t *finding) noexcept {
    return callback(run, [&] {
        check(finding && finding->severity <= GM_ERROR, "invalid finding");
        const auto &f = *finding;
        const auto &inputs = *run->preview.before;
        if (f.master != SIZE_MAX)
            check(f.master < inputs.size(), "invalid finding master");
        if (f.contour != SIZE_MAX) {
            check(f.master != SIZE_MAX && f.contour < inputs[f.master].outline.contours.size(),
                  "invalid finding contour");
        }
        if (f.segment != SIZE_MAX)
            check(f.contour != SIZE_MAX && f.segment < inputs[f.master].outline.contours[f.contour].size(),
                  "invalid finding segment");
        auto &reports = run->preview.reports;
        check(reports.size() < max_reports, "too many findings");
        reports.emplace_back(f, checked_length(f.text, 1024));
        return 1;
    });
}

int stage(gm_run_t *run, size_t i, const gm_outline_t *value) noexcept {
    return callback(run, [&] {
        run->stage(i, value);
        return 1;
    });
}

int remove_seam(gm_run_t *run, size_t contour, size_t seam, gm_interval_t *parameter) noexcept {
    return callback(run, [&] {
        check(run->editable, "inspector cannot remove a node");
        std::vector<Outline> inputs;
        inputs.reserve(run->staged.size());
        for (const auto &m : *run->preview.before)
            inputs.push_back(m.outline);
        auto result = unsubdivide(inputs, contour, seam, limits, run->stop);
        run->ready();
        check(result.stop_reason == StopReason::none, "invalid seam, incompatible masters or geometry limit exceeded");
        if (!result.parameter)
            return 0;
        const gm_interval_t interval{outward(*result.parameter, false), outward(*result.parameter, true)};
        for (std::size_t i = 0; i < result.masters.size(); ++i) {
            const gm_outline_t master(std::move(result.masters[i]));
            run->stage(i, &master);
        }
        if (parameter)
            *parameter = interval;
        return 1;
    }, -1);
}

const gm_host_v1_t host{
    GM_PLUGIN_ABI_V1, sizeof(gm_host_v1_t), gm_last_error, cancelled, report, stage, remove_seam,
    gm_outline_new, gm_outline_clone, gm_outline_free, gm_outline_units_per_em, gm_outline_contour_count,
    gm_outline_anchor_count, gm_outline_read_anchors, gm_outline_append_anchors, gm_outline_transform,
    gm_outline_bounds, gm_outline_area, gm_outline_visit, gm_grid_plan, gm_grid_free, gm_grid_stored,
    gm_grid_implied, gm_grid_count, gm_grid_read, gm_grid_outline, gm_interpolation_hazards
};
} // namespace

extern "C" {
int gm_interpolation_hazards(const gm_outline_t *a, const gm_outline_t *b, unsigned bits,
                             gm_hazard_visitor_fn visitor, void *user) {
    return invoke<int>([&] {
        check(a && b && visitor && bits <= 64, "invalid interpolation audit arguments");
        WorkStats stats;
        validate(a, a->outline, stats);
        validate(b, a->outline, stats);
        const Rational tolerance(1, boost::multiprecision::cpp_int(1) << bits);
        const auto hazards = interpolation_hazards(a->outline, b->outline, tolerance);
        check(hazards.has_value(), "incompatible interpolation masters");
        std::vector<gm_interval_t> times;
        for (const auto &h : *hazards) {
            times.clear();
            for (const auto &t : h.at.exact)
                times.push_back({outward(t, false), outward(t, true)});
            for (const auto &t : h.at.enclosed)
                times.push_back({outward(t[0], false), outward(t[1], true)});
            std::sort(times.begin(), times.end(), [](auto x, auto y) { return x.lower < y.lower; });
            const gm_hazard_t event{name(h.kind), h.contour,
                                    h.kind == HazardKind::area_zero ? SIZE_MAX : h.segment,
                                    times.data(), times.size()};
            check(visitor(&event, user) == 1, "interpolation visitor stopped");
        }
        last_error[0] = 0;
        return 1;
    });
}

gm_editor_t *gm_editor_new(const gm_outline_t *const *masters, size_t count, size_t history) {
    return invoke<gm_editor_t *>([&] {
        check(history <= max_history, "at most 64 history steps");
        return new gm_editor(snapshot(masters, count), history);
    });
}

void gm_editor_free(gm_editor_t *editor) { delete editor; }

uint64_t gm_editor_revision(const gm_editor_t *editor) {
    return invoke<uint64_t>([&] {
        check(editor, "missing editor");
        const std::lock_guard lock(editor->mutex);
        return editor->revision;
    });
}

gm_outline_t *gm_editor_copy(const gm_editor_t *editor, size_t master, uint64_t *revision) {
    return invoke<gm_outline_t *>([&] {
        check(editor, "missing editor");
        Snapshot captured;
        uint64_t number;
        {
            const std::lock_guard lock(editor->mutex);
            captured = editor->current;
            number = editor->revision;
        }
        check(master < captured->size(), "invalid master index");
        auto *copy = new gm_outline_t((*captured)[master].outline);
        if (revision)
            *revision = number;
        return copy;
    });
}

gm_cancel_t *gm_cancel_new(void) { return invoke<gm_cancel_t *>([] { return new gm_cancel_t; }); }
void gm_cancel_request(gm_cancel_t *token) {
    if (token)
        token->source.request_stop();
}
void gm_cancel_free(gm_cancel_t *token) { delete token; }

gm_preview_t *gm_editor_preview(const gm_editor_t *editor, const gm_plugin_v1_t *plugin,
                                const void *options, size_t options_size, const gm_cancel_t *cancel) {
    return invoke<gm_preview_t *>([&] {
        check(editor && plugin, "missing editor or plugin");
        check(plugin->abi_version == GM_PLUGIN_ABI_V1 && plugin->struct_size >= sizeof(gm_plugin_v1_t),
              "unsupported plugin ABI or descriptor size");
        check(plugin->flags <= GM_PLUGIN_EDIT && plugin->run, "invalid plugin flags or entry");
        checked_length(plugin->identifier, 255);
        checked_length(plugin->name, 255);
        check(options || !options_size, "missing plugin options");
        auto preview = std::make_unique<gm_preview_t>();
        {
            const std::lock_guard lock(editor->mutex);
            preview->before = editor->current;
            preview->revision = editor->revision;
        }
        const auto token = cancel ? cancel->source.get_token() : std::stop_token{};
        gm_run_t run(*preview, plugin->flags == GM_PLUGIN_EDIT, token);
        run.ready();
        std::vector<const gm_outline_t *> inputs;
        inputs.reserve(preview->before->size());
        for (const auto &m : *preview->before)
            inputs.push_back(&m);
        const gm_job_v1_t job{GM_PLUGIN_ABI_V1, sizeof(gm_job_v1_t), &run, preview->revision,
                              inputs.data(), inputs.size(), options, options_size};
        const auto status = plugin->run(&host, &job);
        run.ready();
        if (status != 1)
            throw std::runtime_error(*last_error ? last_error : "plugin rejected the operation");
        run.finish();
        run.ready();
        last_error[0] = '\0';
        return preview.release();
    });
}

void gm_preview_free(gm_preview_t *preview) { delete preview; }
uint64_t gm_preview_revision(const gm_preview_t *p) { return p ? p->revision : 0; }
size_t gm_preview_master_count(const gm_preview_t *p) { return p ? p->before->size() : 0; }
int gm_preview_has_edit(const gm_preview_t *p) { return p && p->after; }
const gm_outline_t *gm_preview_before(const gm_preview_t *p, size_t master) {
    return invoke<const gm_outline_t *>([&] {
        check(p && master < p->before->size(), "invalid preview master");
        return &(*p->before)[master];
    });
}
const gm_outline_t *gm_preview_after(const gm_preview_t *p, size_t master) {
    return invoke<const gm_outline_t *>([&] {
        check(p && master < p->before->size(), "invalid preview master");
        return &(*(p->after ? p->after : p->before))[master];
    });
}
size_t gm_preview_finding_count(const gm_preview_t *p) { return p ? p->reports.size() : 0; }
const gm_finding_t *gm_preview_finding(const gm_preview_t *p, size_t index) {
    return invoke<const gm_finding_t *>([&] {
        check(p && index < p->reports.size(), "invalid finding index");
        return &p->reports[index].finding;
    });
}

int gm_editor_commit(gm_editor_t *editor, const gm_preview_t *preview) {
    return invoke<int>([&] {
        check(editor && preview && preview->after, "expected an edit preview");
        const std::lock_guard lock(editor->mutex);
        editor->require_revision(preview->revision);
        check(editor->current == preview->before, "preview belongs to a different editor");
        editor->publish(preview->after);
        return 1;
    });
}

int gm_editor_replace(gm_editor_t *editor, uint64_t expected, const gm_outline_t *const *masters, size_t count) {
    return invoke<int>([&] {
        check(editor, "missing editor");
        auto next = snapshot(masters, count);
        const std::lock_guard lock(editor->mutex);
        editor->require_revision(expected);
        const auto &base = editor->current->front().outline;
        check(count == editor->current->size() && next->front().outline.units_per_em == base.units_per_em &&
              next->front().outline.frame == base.frame, "different master count, units or frame");
        editor->publish(std::move(next));
        return 1;
    });
}

int gm_editor_undo(gm_editor_t *editor, uint64_t expected) {
    return invoke<int>([&] {
        check(editor, "missing editor");
        editor->navigate(expected, editor->past, editor->future);
        return 1;
    });
}
int gm_editor_redo(gm_editor_t *editor, uint64_t expected) {
    return invoke<int>([&] {
        check(editor, "missing editor");
        editor->navigate(expected, editor->future, editor->past);
        return 1;
    });
}
} // extern "C"
