/* Check a planned list both against independently expanded anchors and
 * against a second grid export with zero tolerance on the decoded path. */
#include <glyphometry/anchors.h>
#include <glyphometry/grid.h>

#include <stdio.h>
#include <stdlib.h>

typedef struct {
    size_t contours, stored, implied;
} totals_t;

static int same(gm_grid_point_t a, gm_grid_point_t b) {
    return a.x == b.x && a.y == b.y && a.on_curve == b.on_curve;
}

static int expansion(const gm_grid_point_t *points, size_t n, const gm_anchor_t *nodes, size_t count) {
    size_t seen = 0;
    for (size_t i = 0; i < n; ++i) {
        const gm_grid_point_t p = points[i];
        const gm_grid_point_t prev = points[i ? i - 1 : n - 1];
        if (!p.on_curve && prev.on_curve)
            continue;
        if (seen >= count || p.on_curve > 1)
            return 0;
        const gm_anchor_t *node = &nodes[seen++];
        const double x = p.on_curve ? p.x : ((double)p.x + prev.x) / 2;
        const double y = p.on_curve ? p.y : ((double)p.y + prev.y) / 2;
        if (node->position.x != x || node->position.y != y)
            return 0;
        const gm_grid_point_t next = p.on_curve ? points[(i + 1) % n] : p;
        if (node->degree != (next.on_curve ? 1u : 2u))
            return 0;
        if (!next.on_curve && (node->outgoing.x != next.x || node->outgoing.y != next.y))
            return 0;
    }
    return seen == count;
}

static int contour_matches(const gm_grid_t *grid, const gm_outline_t *path,
                           const gm_grid_t *second, size_t index) {
    const size_t n = gm_grid_count(grid, index);
    const size_t count = gm_outline_anchor_count(path, index);
    if (!n || !count || n != gm_grid_count(second, index) ||
        n > SIZE_MAX / sizeof(gm_grid_point_t) || count > SIZE_MAX / sizeof(gm_anchor_t))
        return 0;
    gm_grid_point_t *a = malloc(n * sizeof(*a));
    gm_grid_point_t *b = malloc(n * sizeof(*b));
    gm_anchor_t *nodes = malloc(count * sizeof(*nodes));
    int ok = a && b && nodes &&
             gm_grid_read(grid, 0, index, a, n) && gm_grid_read(second, 0, index, b, n) &&
             gm_outline_read_anchors(path, index, GM_ANCHORS_EXACT, nodes, count) &&
             expansion(a, n, nodes, count);
    for (size_t i = 0; ok && i < n; ++i)
        ok = same(a[i], b[i]);
    free(nodes);
    free(b);
    free(a);
    return ok;
}

static int replay(const gm_outline_t *original, totals_t *totals) {
    gm_grid_t *grid = gm_grid_plan(&original, 1, 0.25, 1);
    if (!grid)
        return 0;
    gm_outline_t *path = gm_grid_outline(grid, 0);
    const gm_outline_t *master = path;
    gm_grid_t *second = path ? gm_grid_plan(&master, 1, 0.25, 0) : NULL;
    const size_t count = gm_outline_contour_count(original);
    int ok = second && gm_outline_units_per_em(original) == gm_outline_units_per_em(path) &&
             count == gm_outline_contour_count(path) &&
             gm_grid_stored(grid) == gm_grid_stored(second) && gm_grid_implied(grid) == gm_grid_implied(second);
    for (size_t i = 0; ok && i < count; ++i)
        ok = contour_matches(grid, path, second, i);
    if (ok) {
        totals->contours += count;
        totals->stored += gm_grid_stored(grid);
        totals->implied += gm_grid_implied(grid);
    }
    gm_grid_free(second);
    gm_outline_free(path);
    gm_grid_free(grid);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: reader_grid_roundtrip static-font ...\n");
        return 2;
    }
    for (int i = 1; i < argc; ++i) {
        gm_font_t *font = gm_font_open(argv[i]);
        if (!font) {
            fprintf(stderr, "%s %s\n", argv[i], gm_last_error());
            return 1;
        }
        totals_t totals = {0};
        const size_t glyphs = gm_font_glyph_count(font);
        for (size_t gid = 0; gid < glyphs; ++gid) {
            gm_outline_t *o = gm_font_outline(font, (uint32_t)gid);
            if (!o || !replay(o, &totals)) {
                fprintf(stderr, "%s gid=%zu grid replay failed %s\n", argv[i], gid, gm_last_error());
                gm_outline_free(o);
                gm_font_free(font);
                return 1;
            }
            gm_outline_free(o);
        }
        gm_font_free(font);
        printf("%s glyphs=%zu contours=%zu stored=%zu implied=%zu mismatches=0\n",
               argv[i], glyphs, totals.contours, totals.stored, totals.implied);
    }
    return 0;
}
