/* A small host for trusted native modules. All changes stay in memory. */
#include <glyphometry/editor.h>

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

static void fail(const char *what) {
    fprintf(stderr, "%s\n", what);
    exit(EXIT_FAILURE);
}

static gm_preview_t *preview(gm_editor_t *editor, const char *path, const size_t *selection) {
    /* Require an explicit path. Only load modules you trust as native code. */
#if defined(_WIN32)
    if (!path[0] || path[1] != ':' || (path[2] != '/' && path[2] != '\\'))
        fail("Provide an absolute drive path to the module");
    HMODULE library = LoadLibraryExA(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!library)
        fail("Could not load the module");
    FARPROC symbol = GetProcAddress(library, GM_PLUGIN_ENTRY_V1);
#else
    if (path[0] != '/')
        fail("Provide an absolute path to the module");
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!library)
        fail(dlerror());
    void *symbol = dlsym(library, GM_PLUGIN_ENTRY_V1);
#endif
    if (!symbol)
        fail("Missing " GM_PLUGIN_ENTRY_V1);
    gm_plugin_entry_v1_fn entry;
    _Static_assert(sizeof entry == sizeof symbol, "Unsupported function pointer representation");
    memcpy(&entry, &symbol, sizeof entry);
    const gm_plugin_v1_t *plugin = entry();
    if (selection && (!plugin || plugin->abi_version != GM_PLUGIN_ABI_V1 ||
                      plugin->struct_size < sizeof *plugin || !plugin->identifier ||
                      strcmp(plugin->identifier, "glyphometry.remove-node")))
        fail("Variable previews require the remove_node module");
    gm_preview_t *result = gm_editor_preview(editor, plugin, selection,
                                             selection ? 2 * sizeof *selection : 0, NULL);
    if (!result)
        fail(gm_last_error());
    printf("%s\n", plugin->name);
#if defined(_WIN32)
    if (!FreeLibrary(library))
        fail("Could not unload the module");
#else
    if (dlclose(library))
        fail(dlerror());
#endif
    return result;
}

/* The same arch at opposite heights, each split halfway. At the middle
 * of the interpolation the contour collapses to a horizontal line. */
static gm_outline_t *arch(double h) {
    gm_outline_t *o = gm_outline_new(1000);
    if (!o || !gm_outline_move_to(o, 0, 0) ||
        !gm_outline_cubic_to(o, 0, h / 2, 100, 3 * h / 4, 200, 3 * h / 4) ||
        !gm_outline_cubic_to(o, 300, 3 * h / 4, 400, h / 2, 400, 0) || !gm_outline_close(o))
        fail(gm_last_error());
    return o;
}

static size_t index_arg(const char *arg, size_t maximum) {
    char *end;
    errno = 0;
    const uintmax_t n = strtoumax(arg, &end, 10);
    if (errno || *arg < '0' || *arg > '9' || *end || n > maximum)
        fail("Invalid index");
    return (size_t)n;
}

static gm_outline_t *load(const char *path, const char *gid) {
    const uint32_t n = (uint32_t)index_arg(gid, UINT16_MAX);
    gm_font_t *font = gm_font_open(path);
    if (!font)
        fail(gm_last_error());
    gm_outline_t *o = gm_font_outline(font, n);
    gm_font_free(font);
    if (!o)
        fail(gm_last_error());
    return o;
}

static size_t anchors(const gm_outline_t *o) {
    size_t n = 0;
    for (size_t i = 0; i < gm_outline_contour_count(o); ++i)
        n += gm_outline_anchor_count(o, i);
    return n;
}

static void show(gm_editor_t *editor, const char *path, const size_t *selection) {
    gm_preview_t *proposal = preview(editor, path, selection);
    /* The module has already been unloaded at this point. */
    for (size_t i = 0; i < gm_preview_finding_count(proposal); ++i) {
        const gm_finding_t *f = gm_preview_finding(proposal, i);
        if (f->master != SIZE_MAX)
            printf("master %zu ", f->master);
        if (f->contour != SIZE_MAX)
            printf("contour %zu ", f->contour);
        if (f->segment != SIZE_MAX)
            printf("segment %zu ", f->segment);
        puts(f->text);
    }
    if (gm_preview_has_edit(proposal)) {
        for (size_t i = 0; i < gm_preview_master_count(proposal); ++i)
            printf("master %zu anchors %zu -> %zu\n", i, anchors(gm_preview_before(proposal, i)),
                   anchors(gm_preview_after(proposal, i)));
        if (!selection) {
            const uint64_t base = gm_preview_revision(proposal);
            if (!gm_editor_commit(editor, proposal) || !gm_editor_undo(editor, base + 1) ||
                !gm_editor_redo(editor, base + 2))
                fail(gm_last_error());
        }
    } else if (selection)
        fail("The module did not reproduce the checked merge");
    printf("revision=%" PRIu64 "\n", gm_editor_revision(editor));
    gm_preview_free(proposal);
}

static double coordinate(const char *arg) {
    char *end;
    errno = 0;
    const double value = strtod(arg, &end);
    if (errno || end == arg || *end || !isfinite(value))
        fail("Invalid axis coordinate");
    return value;
}

static void location(const char *label, const gm_axis_t *axes, const gm_interval_t *values, size_t n) {
    printf("%s", label);
    for (size_t i = 0; i < n; ++i)
        printf(" %s=[%.17g, %.17g]", axes[i].tag, values[i].lower, values[i].upper);
    putchar('\n');
}

/* The input font stays immutable. Prove the request over the entire box
 * before loading a module. Only show the lower corner in the editor. */
static void variable_preview(int argc, char **argv) {
    if (argc < 7)
        fail("usage: glyphometry-host MODULE --variable FONT GID CONTOUR SEAM [LOW HIGH] ...");
    const uint32_t gid = (uint32_t)index_arg(argv[4], UINT16_MAX);
    const size_t selection[] = {index_arg(argv[5], SIZE_MAX), index_arg(argv[6], SIZE_MAX)};
    gm_font_t *font = gm_font_open(argv[3]);
    if (!font)
        fail(gm_last_error());
    const size_t n = gm_font_axis_count(font);
    if (!n || n > 256 || (argc != 7 && (size_t)(argc - 7) != 2 * n))
        fail("Expected a variable font and either no bounds or one interval per axis");
    gm_axis_t axes[256];
    gm_interval_t box[256], witness[256], reference[256];
    double lower[256];
    for (size_t i = 0; i < n; ++i) {
        if (!gm_font_axis(font, i, &axes[i]))
            fail(gm_last_error());
        box[i].lower = argc == 7 ? axes[i].minimum : coordinate(argv[7 + 2 * i]);
        box[i].upper = argc == 7 ? axes[i].maximum : coordinate(argv[8 + 2 * i]);
        lower[i] = box[i].lower;
    }
    gm_variation_join_t report;
    if (!gm_font_check_join(font, gid, selection[0], selection[1], box, n, 4096, NULL,
                            &report, witness, reference))
        fail(gm_last_error());
    location("scope", axes, box, n);
    printf("checked=%zu vertices=%zu\n", report.checked, report.vertices);
    if (report.decision != GM_JOIN_MERGEABLE) {
        if (report.decision == GM_JOIN_PARAMETER_MISMATCH)
            location("conflicting cut", axes, reference, n);
        location("keep node", axes, witness, n);
        gm_font_free(font);
        return;
    }
    gm_outline_t *drawing = gm_font_outline_at(font, gid, lower, n);
    gm_font_free(font);
    if (!drawing)
        fail(gm_last_error());
    const gm_outline_t *input = drawing;
    gm_editor_t *editor = gm_editor_new(&input, 1, 0);
    gm_outline_free(drawing);
    if (!editor)
        fail(gm_last_error());
    printf("common cut=[%.17g, %.17g], preview at lower corner\n",
           report.parameter.lower, report.parameter.upper);
    show(editor, argv[1], selection);
    gm_editor_free(editor);
}

int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[2], "--variable")) {
        variable_preview(argc, argv);
        return 0;
    }
    if (argc < 2 || argc % 2 || argc > 514)
        fail("usage: glyphometry-host /absolute/path/to/module [font gid] ...");
    gm_outline_t *owned[256];
    const gm_outline_t *inputs[256];
    const size_t count = argc == 2 ? 2 : (size_t)(argc - 2) / 2;
    for (size_t i = 0; i < count; ++i) {
        owned[i] = argc == 2 ? arch(i ? -320 : 320) : load(argv[2 + 2 * i], argv[3 + 2 * i]);
        inputs[i] = owned[i];
    }
    gm_editor_t *editor = gm_editor_new(inputs, count, 8);
    if (!editor)
        fail(gm_last_error());
    for (size_t i = 0; i < count; ++i)
        gm_outline_free(owned[i]);
    show(editor, argv[1], NULL);
    gm_editor_free(editor);
    return 0;
}
