#include "module.h"

/* Option bytes are two size_t values, contour and outgoing segment. */
static int remove_node(const gm_host_v1_t *api, const gm_job_v1_t *job) {
    size_t selection[2] = {0, 1};
    if (!compatible(api, job))
        return 0;
    if (job->options_size) {
        if (job->options_size != sizeof selection)
            return 0;
        memcpy(selection, job->options, sizeof selection);
    }
    gm_interval_t cut;
    const int merged = api->unsubdivide(job->run, selection[0], selection[1], &cut);
    if (merged < 0)
        return 0;
    char text[160];
    if (merged)
        snprintf(text, sizeof text, "Common subdivision at t in [%.17g, %.17g]", cut.lower, cut.upper);
    else
        snprintf(text, sizeof text, "No common subdivision. Keep this node.");
    const gm_finding_t note = {merged ? GM_NOTE : GM_WARNING, 0, selection[0], selection[1], text};
    return api->report(job->run, &note);
}

GM_PLUGIN_EXPORT const gm_plugin_v1_t *gm_plugin_entry_v1(void) {
    static const gm_plugin_v1_t plugin = {
        GM_PLUGIN_ABI_V1, sizeof(gm_plugin_v1_t), "glyphometry.remove-node", "Remove subdivision", GM_PLUGIN_EDIT,
        remove_node
    };
    return &plugin;
}
