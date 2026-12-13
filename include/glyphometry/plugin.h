#pragma once

#include <glyphometry/anchors.h>
#include <glyphometry/grid.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Native C ABI. A module includes this header and uses only the supplied
 * table. No engine library or C++ runtime is needed to link a C module. */
#define GM_PLUGIN_ABI_V1 UINT32_C(1)
#define GM_PLUGIN_EDIT UINT32_C(1)
#define GM_NOTE UINT32_C(0)
#define GM_WARNING UINT32_C(1)
#define GM_ERROR UINT32_C(2)

#if defined(_WIN32)
#  define GM_PLUGIN_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#  define GM_PLUGIN_EXPORT __attribute__((visibility("default")))
#else
#  define GM_PLUGIN_EXPORT
#endif

typedef struct gm_run gm_run_t;

/* Borrowed for one synchronous call on the invoking thread. A host may
 * concurrently preview a different revision. Never retain the pointers. */
typedef struct gm_job_v1 {
    uint32_t abi_version, struct_size;
    gm_run_t *run;
    uint64_t revision;
    const gm_outline_t *const *masters;
    size_t master_count;
    const void *options;
    size_t options_size;
} gm_job_v1_t;

/* Use SIZE_MAX for an unspecified index and omit all its children.
 * Text must be NUL terminated and no longer than 1024 bytes. */
typedef struct gm_finding {
    uint32_t severity;
    size_t master, contour, segment;
    const char *text;
} gm_finding_t;

/* Borrowed for one call. Each interval encloses a transition on the
 * interpolation axis. A zero count can indicate a persistent condition.
 * segment is SIZE_MAX for a contour-wide event. */
typedef struct gm_hazard {
    const char *kind;
    size_t contour, segment;
    const gm_interval_t *times;
    size_t count;
} gm_hazard_t;
typedef int (*gm_hazard_visitor_fn)(const gm_hazard_t *, void *user);

typedef struct gm_host_v1 {
    uint32_t abi_version, struct_size;
    const char *(*last_error)(void);
    int (*cancelled)(const gm_run_t *);
    /* Copies the finding or outline before returning. A failed report or
     * stage invalidates the whole edit, even if the plugin ignores it. */
    int (*report)(gm_run_t *, const gm_finding_t *);
    int (*stage)(gm_run_t *, size_t master, const gm_outline_t *);
    /* Stage a lossless merge in all masters. 1 = staged, 0 = no common
     * subdivision, -1 = error. The parameter enclosure may be NULL. */
    int (*unsubdivide)(gm_run_t *, size_t contour, size_t seam, gm_interval_t *parameter);

    gm_outline_t *(*outline_new)(unsigned);
    gm_outline_t *(*outline_clone)(const gm_outline_t *);
    void (*outline_free)(gm_outline_t *);
    unsigned (*units_per_em)(const gm_outline_t *);
    size_t (*contour_count)(const gm_outline_t *);
    size_t (*anchor_count)(const gm_outline_t *, size_t contour);
    int (*read_anchors)(const gm_outline_t *, size_t contour, uint32_t flags, gm_anchor_t *, size_t capacity);
    int (*append_anchors)(gm_outline_t *, const gm_anchor_t *, size_t count);
    gm_outline_t *(*transform)(const gm_outline_t *, double xx, double xy, double yx, double yy, double dx, double dy);
    int (*bounds)(const gm_outline_t *, double *, double *, double *, double *);
    int (*area)(const gm_outline_t *, double *);
    int (*visit)(const gm_outline_t *, const gm_path_sink_t *, void *);

    gm_grid_t *(*grid_plan)(const gm_outline_t *const *, size_t, double curve_tolerance, double grid_tolerance);
    void (*grid_free)(gm_grid_t *);
    size_t (*grid_stored)(const gm_grid_t *);
    size_t (*grid_implied)(const gm_grid_t *);
    size_t (*grid_count)(const gm_grid_t *, size_t contour);
    int (*grid_read)(const gm_grid_t *, size_t master, size_t contour, gm_grid_point_t *, size_t capacity);
    gm_outline_t *(*grid_outline)(const gm_grid_t *, size_t master);
    /* Each visit returns 1 to continue. A stopped visit returns 0. */
    int (*interpolation_hazards)(const gm_outline_t *, const gm_outline_t *, unsigned bits,
                                 gm_hazard_visitor_fn, void *);
} gm_host_v1_t;

typedef int (*gm_plugin_run_v1_fn)(const gm_host_v1_t *, const gm_job_v1_t *);

typedef struct gm_plugin_v1 {
    uint32_t abi_version, struct_size;
    const char *identifier; /* Stable identifier, e.g. "org.example.check-joins". */
    const char *name;
    uint32_t flags;         /* Zero for an inspector, GM_PLUGIN_EDIT for edits. */
    gm_plugin_run_v1_fn run;
} gm_plugin_v1_t;

#define GM_PLUGIN_ENTRY_V1 "gm_plugin_entry_v1"
typedef const gm_plugin_v1_t *(*gm_plugin_entry_v1_fn)(void);

/* For C++ modules the prior declaration gives the entry C linkage.
 * Define GM_BUILD_PLUGIN only in the module that supplies the entry. */
#if defined(GM_BUILD_PLUGIN)
GM_PLUGIN_EXPORT const gm_plugin_v1_t *gm_plugin_entry_v1(void);
#endif

#ifdef __cplusplus
}
#endif
