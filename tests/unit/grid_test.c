#include <glyphometry/anchors.h>
#include <glyphometry/grid.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void require(int ok, const char *message) {
    if (!ok) {
        fprintf(stderr, "%s (%s)\n", message, gm_last_error());
        exit(1);
    }
}

static gm_outline_t *loop(double start_x) {
    gm_outline_t *o = gm_outline_new(2048);
    require(o && gm_outline_move_to(o, start_x, 1) &&
            gm_outline_quad_to(o, 0, 0, 1.5, 0) && gm_outline_quad_to(o, 3, 0, 3, 1) &&
            gm_outline_quad_to(o, 3, 2, 1.5, 2) && gm_outline_quad_to(o, 0, 2, start_x, 1) &&
            gm_outline_close(o), "build four arcs");
    return o;
}

static void shared_knots(void) {
    gm_outline_t *a = loop(0), *b = loop(-1);
    const gm_outline_t *masters[] = {a, b};
    gm_grid_t *exact = gm_grid_plan(masters, 2, 0.25, 0);
    gm_grid_t *loose = gm_grid_plan(masters, 2, 0.25, 1);
    gm_outline_free(a);
    gm_outline_free(b);
    require(exact && loose, "two independent plans");
    require(gm_grid_stored(exact) == 5 && gm_grid_implied(exact) == 3 &&
            gm_grid_count(exact, 0) == 5, "one explicit seam shared across masters");
    require(gm_grid_stored(loose) == 4 && gm_grid_implied(loose) == 4, "all nodes implied");
    gm_grid_point_t points[6] = {{0}};
    for (size_t i = 0; i < 2; ++i) {
        require(gm_grid_read(exact, i, 0, points, 6), "read exact points");
        require(points[0].on_curve == 1 && points[0].x == -(int)i && points[0].y == 1, "seam");
        require(points[5].on_curve == 0 && points[5].x == 0 && points[5].y == 0, "spare point");
        for (size_t j = 1; j < 5; ++j)
            require(!points[j].on_curve, "off-curve flag");
    }
    gm_outline_t *decoded = gm_grid_outline(loose, 1);
    gm_grid_free(loose);
    gm_grid_free(exact);
    gm_anchor_t nodes[4];
    require(decoded && gm_outline_units_per_em(decoded) == 2048 &&
            gm_outline_read_anchors(decoded, 0, GM_ANCHORS_EXACT, nodes, 4), "independent outline");
    require(nodes[0].position.x == 0 && nodes[0].position.y == 1 && nodes[1].position.x == 1.5 &&
            nodes[2].position.x == 3 && nodes[3].position.x == 1.5, "cyclic midpoints retain half units");
    gm_outline_free(decoded);
}

static gm_outline_t *arch(double y) {
    gm_outline_t *o = gm_outline_new(1000);
    require(o && gm_outline_move_to(o, 0, 0) && gm_outline_cubic_to(o, 8, 16, 16, y, 24, 0) &&
            gm_outline_close(o), "build cubic");
    return o;
}

static void reduce_cubics(void) {
    gm_outline_t *a = arch(16), *b = arch(28);
    const gm_outline_t *masters[] = {a, b};
    gm_grid_t *grid = gm_grid_plan(masters, 2, 0.25, 1);
    require(grid != NULL, "cubic plan");
    for (size_t i = 0; i < 2; ++i) {
        gm_outline_t *o = gm_grid_outline(grid, i);
        gm_anchor_t nodes[3];
        require(o && gm_outline_anchor_count(o, 0) == 3 &&
                gm_outline_read_anchors(o, 0, GM_ANCHORS_EXACT, nodes, 3) &&
                nodes[0].degree == 2 && nodes[1].degree == 2 && nodes[2].degree == 1, "shared partition");
        gm_outline_free(o);
    }
    gm_grid_free(grid);
    gm_outline_free(a);
    gm_outline_free(b);
}

static void degenerate_lines(void) {
    gm_outline_t *o = gm_outline_new(1000);
    const gm_anchor_t single = {.position = {1, 2}, .degree = 1};
    require(gm_outline_append_anchors(o, &single, 1), "zero line");
    require(gm_outline_move_to(o, -1.5, -0.5) && gm_outline_line_to(o, -1.25, 0.25) &&
            gm_outline_close(o), "two lines");
    const gm_outline_t *input[] = {o};
    require(!gm_grid_plan(input, 1, 0.25, 0.7) && strstr(gm_last_error(), "contour 1"),
            "first infeasible contour");
    gm_grid_t *grid = gm_grid_plan(input, 1, 0.25, 1);
    require(grid && gm_grid_count(grid, 0) == 1 && gm_grid_count(grid, 1) == 2, "line point counts");
    gm_grid_point_t pts[2];
    require(gm_grid_read(grid, 0, 1, pts, 2) && pts[0].x == -1 && pts[0].y == 0 &&
            pts[1].x == -1 && pts[1].y == 0 && pts[0].on_curve && pts[1].on_curve, "half ties and collapse");
    gm_outline_t *decoded = gm_grid_outline(grid, 0);
    require(decoded && gm_outline_anchor_count(decoded, 0) == 1 &&
            gm_outline_anchor_count(decoded, 1) == 2, "retain all collapsed segments");
    gm_outline_free(decoded);
    gm_grid_free(grid);
    gm_outline_free(o);
}

static void bounds(void) {
    gm_outline_t *o = gm_outline_new(1000);
    const gm_outline_t *input[] = {o};
    gm_anchor_t node = {.position = {INT32_MIN, INT32_MAX}, .degree = 1};
    require(gm_outline_append_anchors(o, &node, 1), "integer limits");
    gm_grid_t *grid = gm_grid_plan(input, 1, 0.25, 0);
    gm_grid_point_t out = {99, -77, 3};
    require(grid && !gm_grid_read(grid, 0, 0, &out, 0) && !gm_grid_read(grid, 0, 0, NULL, 1) &&
            !gm_grid_read(grid, SIZE_MAX, 0, &out, 1) && !gm_grid_read(grid, 0, SIZE_MAX, &out, 1) &&
            !gm_grid_read(NULL, 0, 0, &out, 1) && out.x == 99 && out.y == -77 && out.on_curve == 3,
            "failure preserves caller storage");
    require(!gm_grid_outline(grid, 1) && !gm_grid_outline(NULL, 0) && !gm_grid_count(grid, SIZE_MAX) &&
            !gm_grid_implied(NULL) && !gm_grid_stored(NULL) && *gm_last_error(), "invalid indices or handles");
    require(gm_grid_read(grid, 0, 0, &out, 1) && !*gm_last_error() && out.x == INT32_MIN &&
            out.y == INT32_MAX && out.on_curve == 1, "full signed range");
    gm_grid_free(grid);
    node.position.y += 0.5;
    require(gm_outline_append_anchors(o, &node, 1) && !gm_grid_plan(input, 1, 0.25, 1) &&
            strstr(gm_last_error(), "32-bit"), "rounding overflow is rejected");
    gm_outline_free(o);
}

static void invalid_inputs(void) {
    gm_outline_t *a = gm_outline_new(1000), *b = gm_outline_new(1024), *c = arch(16);
    const gm_outline_t *masters[] = {a, b, c, NULL};
    require(!gm_grid_plan(masters, 0, 1, 1) && !gm_grid_plan(masters, 257, 1, 1) &&
            !gm_grid_plan(masters, SIZE_MAX, 1, 1) && !gm_grid_plan(NULL, 1, 1, 1) &&
            !gm_grid_plan(masters + 3, 1, 1, 1), "master arguments");
    require(!gm_grid_plan(masters, 1, 0, 1) && !gm_grid_plan(masters, 1, NAN, 0) &&
            !gm_grid_plan(masters, 1, INFINITY, 0) && !gm_grid_plan(masters, 1, 1, -0.1) &&
            !gm_grid_plan(masters, 1, 1, NAN) && !gm_grid_plan(masters, 1, 1, INFINITY), "tolerance limits");
    require(!gm_grid_plan(masters, 2, 1, 1) && strstr(gm_last_error(), "units"), "units mismatch");
    masters[1] = c;
    require(!gm_grid_plan(masters, 2, 1, 1) && strstr(gm_last_error(), "incompatible"), "topology mismatch");
    gm_grid_t *empty = gm_grid_plan(masters, 1, 0.25, 0);
    require(empty && !gm_grid_stored(empty) && !gm_grid_implied(empty) && !*gm_last_error(),
            "empty glyph has no points");
    gm_outline_t *blank = gm_grid_outline(empty, 0);
    require(blank && !gm_outline_contour_count(blank) && !gm_grid_outline(empty, 1), "empty master");
    gm_outline_free(blank);
    gm_grid_free(empty);
    gm_grid_free(NULL);
    require(gm_outline_move_to(a, 0, 0) && !gm_grid_plan(masters, 1, 1, 1), "open path");
    gm_outline_free(a);
    gm_outline_free(b);
    gm_outline_free(c);
}

static void batch_limit(void) {
    const gm_outline_t *masters[256];
    gm_outline_t *o = gm_outline_new(1000);
    for (size_t i = 0; i < 256; ++i)
        masters[i] = o;
    gm_grid_t *empty = gm_grid_plan(masters, 256, 1, 1);
    require(empty != NULL, "256 masters");
    gm_grid_free(empty);
    require(gm_outline_move_to(o, 0, 0), "batch start");
    for (int i = 1; i <= 256; ++i)
        require(gm_outline_line_to(o, i, i % 2), "batch line");
    require(gm_outline_close(o) && !gm_grid_plan(masters, 256, 1, 1) && strstr(gm_last_error(), "piece limit"),
            "combined segment limit");
    gm_outline_free(o);
}

int main(void) {
    shared_knots();
    reduce_cubics();
    degenerate_lines();
    bounds();
    invalid_inputs();
    batch_limit();
    return 0;
}
