#pragma once

#include <glyphometry/plugin.h>

#include <stdio.h>
#include <string.h>

static int compatible(const gm_host_v1_t *api, const gm_job_v1_t *job) {
    return api && job && api->abi_version == GM_PLUGIN_ABI_V1 && job->abi_version == GM_PLUGIN_ABI_V1 &&
           api->struct_size >= sizeof(*api) && job->struct_size >= sizeof(*job);
}
