/* A small host for trusted native modules. All changes stay in memory. */
#include <glyphometry/editor.h>

#include <errno.h>
#include <inttypes.h>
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

static gm_preview_t *preview(gm_editor_t *editor, const char *path) {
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
    gm_preview_t *result = gm_editor_preview(editor, plugin, NULL, 0, NULL);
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

static gm_outline_t *load(const char *path, const char *gid) {
    char *end;
    errno = 0;
    const unsigned long n = strtoul(gid, &end, 10);
    if (errno || *gid < '0' || *gid > '9' || *end || n > UINT16_MAX)
        fail("Invalid glyph index");
    gm_font_t *font = gm_font_open(path);
    if (!font)
        fail(gm_last_error());
    gm_outline_t *o = gm_font_outline(font, (uint32_t)n);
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

int main(int argc, char **argv) {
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

    gm_preview_t *proposal = preview(editor, argv[1]);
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
        for (size_t i = 0; i < count; ++i)
            printf("master %zu anchors %zu -> %zu\n", i, anchors(gm_preview_before(proposal, i)),
                   anchors(gm_preview_after(proposal, i)));
        const uint64_t base = gm_preview_revision(proposal);
        if (!gm_editor_commit(editor, proposal) || !gm_editor_undo(editor, base + 1) ||
            !gm_editor_redo(editor, base + 2))
            fail(gm_last_error());
    }
    printf("revision=%" PRIu64 "\n", gm_editor_revision(editor));
    gm_preview_free(proposal);
    gm_editor_free(editor);
    return 0;
}
