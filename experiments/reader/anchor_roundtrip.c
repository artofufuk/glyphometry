/* Compare the C path stream with the anchor array before and after importing it. */
#include <glyphometry/anchors.h>

#include <stdio.h>
#include <stdlib.h>

typedef struct {
    size_t count;
    gm_anchor_t *anchors;
} path_t;

typedef struct {
    const path_t *paths;
    size_t count, contour, segment;
    int open, failed;
} reader_t;

static int same(gm_xy_t p, double x, double y) {
    return p.x == x && p.y == y;
}

static void move_to(double x, double y, void *user) {
    reader_t *r = user;
    if (r->open || r->contour >= r->count || !same(r->paths[r->contour].anchors[0].position, x, y))
        r->failed = 1;
    r->open = 1;
    r->segment = 0;
}

static void edge(reader_t *r, uint32_t degree, double ax, double ay, double bx, double by, double x, double y) {
    if (r->failed || !r->open || r->segment >= r->paths[r->contour].count) {
        r->failed = 1;
        return;
    }
    const path_t p = r->paths[r->contour];
    const gm_anchor_t *a = &p.anchors[r->segment++];
    const gm_anchor_t *b = &p.anchors[r->segment % p.count];
    if (a->degree != degree || !same(b->position, x, y) ||
        (degree > 1 && (!same(a->outgoing, ax, ay) || !same(b->incoming, bx, by))))
        r->failed = 1;
}

static void line_to(double x, double y, void *user) {
    edge(user, 1, 0, 0, 0, 0, x, y);
}

static void quad_to(double cx, double cy, double x, double y, void *user) {
    edge(user, 2, cx, cy, cx, cy, x, y);
}

static void cubic_to(double ax, double ay, double bx, double by, double x, double y, void *user) {
    edge(user, 3, ax, ay, bx, by, x, y);
}

static void close_path(void *user) {
    reader_t *r = user;
    if (r->failed || !r->open || r->segment != r->paths[r->contour].count)
        r->failed = 1;
    r->open = 0;
    ++r->contour;
}

static int matches(const gm_outline_t *o, const path_t *paths, size_t count) {
    const gm_path_sink_t sink = {move_to, line_to, quad_to, cubic_to, close_path};
    reader_t r = {.paths = paths, .count = count};
    return gm_outline_visit(o, &sink, &r) && !r.failed && !r.open && r.contour == count;
}

static int roundtrip(const gm_outline_t *o, size_t *total) {
    const size_t n = gm_outline_contour_count(o);
    path_t *paths = calloc(n, sizeof(*paths));
    if (n && !paths)
        return 0;
    gm_outline_t *copy = gm_outline_new(gm_outline_units_per_em(o));
    int ok = 0;
    if (!copy)
        goto done;
    for (size_t i = 0; i < n; ++i) {
        const size_t count = gm_outline_anchor_count(o, i);
        if (!count || count > SIZE_MAX / sizeof(gm_anchor_t))
            goto done;
        paths[i].count = count;
        paths[i].anchors = malloc(count * sizeof(gm_anchor_t));
        if (!paths[i].anchors || !gm_outline_read_anchors(o, i, GM_ANCHORS_EXACT, paths[i].anchors, count) ||
            !gm_outline_append_anchors(copy, paths[i].anchors, count))
            goto done;
        *total += count;
    }
    ok = matches(o, paths, n) && matches(copy, paths, n);
done:
    gm_outline_free(copy);
    for (size_t i = 0; i < n; ++i)
        free(paths[i].anchors);
    free(paths);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: reader_anchor_roundtrip static-font ...\n");
        return 2;
    }
    for (int i = 1; i < argc; ++i) {
        gm_font_t *font = gm_font_open(argv[i]);
        if (!font) {
            fprintf(stderr, "%s: %s\n", argv[i], gm_last_error());
            return 1;
        }
        size_t total = 0;
        const size_t n = gm_font_glyph_count(font);
        for (size_t gid = 0; gid < n; ++gid) {
            gm_outline_t *o = gm_font_outline(font, (uint32_t)gid);
            const int ok = o && roundtrip(o, &total);
            gm_outline_free(o);
            if (!ok) {
                fprintf(stderr, "%s glyph %zu failed anchor round trip: %s\n", argv[i], gid, gm_last_error());
                gm_font_free(font);
                return 1;
            }
        }
        printf("%s glyphs=%zu anchors=%zu mismatches=0\n", argv[i], n, total);
        gm_font_free(font);
    }
    return 0;
}
