#include "module.h"

struct inspection {
    const gm_host_v1_t *api;
    gm_run_t *run;
    size_t left;
};

static int visit(const gm_hazard_t *event, void *user) {
    const struct inspection *in = user;
    if (in->api->cancelled(in->run))
        return 0;
    char text[200];
    for (size_t i = 0; i < event->count || i == 0; ++i) {
        if (event->count)
            snprintf(text, sizeof text, "%s between masters %zu and %zu, t in [%.17g, %.17g]",
                     event->kind, in->left, in->left + 1, event->times[i].lower, event->times[i].upper);
        else
            snprintf(text, sizeof text, "%s between masters %zu and %zu", event->kind, in->left, in->left + 1);
        const gm_finding_t note = {GM_WARNING, in->left, event->contour, event->segment, text};
        if (!in->api->report(in->run, &note))
            return 0;
    }
    return 1;
}

/* The supplied masters describe a sequence along a single design axis. */
static int inspect(const gm_host_v1_t *api, const gm_job_v1_t *job) {
    if (!compatible(api, job) || job->master_count < 2 || job->options_size)
        return 0;
    for (size_t m = 1; m < job->master_count; ++m) {
        struct inspection in = {api, job->run, m - 1};
        if (api->cancelled(job->run) ||
            !api->interpolation_hazards(job->masters[m - 1], job->masters[m], 32, visit, &in))
            return 0;
    }
    return 1;
}

GM_PLUGIN_EXPORT const gm_plugin_v1_t *gm_plugin_entry_v1(void) {
    static const gm_plugin_v1_t plugin = {
        GM_PLUGIN_ABI_V1, sizeof(gm_plugin_v1_t), "glyphometry.inspect", "Inspect interpolation", 0, inspect
    };
    return &plugin;
}
