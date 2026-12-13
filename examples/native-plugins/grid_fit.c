#include "module.h"

/* Option bytes are two doubles in design units, before and after rounding. */
static int grid_fit(const gm_host_v1_t *api, const gm_job_v1_t *job) {
    double tolerance[2] = {0.25, 1.0};
    if (!compatible(api, job))
        return 0;
    if (job->options_size) {
        if (job->options_size != sizeof tolerance)
            return 0;
        memcpy(tolerance, job->options, sizeof tolerance);
    }
    gm_grid_t *grid = api->grid_plan(job->masters, job->master_count, tolerance[0], tolerance[1]);
    if (!grid)
        return 0;
    int ok = 1;
    for (size_t m = 0; ok && m < job->master_count; ++m) {
        if (api->cancelled(job->run)) {
            ok = 0;
            break;
        }
        gm_outline_t *next = api->grid_outline(grid, m);
        ok = next && api->stage(job->run, m, next);
        api->outline_free(next);
    }
    if (ok) {
        char text[176];
        snprintf(text, sizeof text, "%zu stored and %zu implied points per master, error at most %.17g %s",
                 api->grid_stored(grid), api->grid_implied(grid), tolerance[1], tolerance[1] == 1 ? "unit" : "units");
        const gm_finding_t note = {GM_NOTE, SIZE_MAX, SIZE_MAX, SIZE_MAX, text};
        ok = api->report(job->run, &note);
    }
    api->grid_free(grid);
    return ok;
}

GM_PLUGIN_EXPORT const gm_plugin_v1_t *gm_plugin_entry_v1(void) {
    static const gm_plugin_v1_t plugin = {
        GM_PLUGIN_ABI_V1, sizeof(gm_plugin_v1_t), "glyphometry.grid-fit", "Plan TrueType points", GM_PLUGIN_EDIT,
        grid_fit
    };
    return &plugin;
}
