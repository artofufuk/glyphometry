/* Pure C11 test of the glyphometry C ABI and font-engine workflow. */
#include <glyphometry/c_api.h>

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void require(int ok, const char *label) {
    if (!ok) {
        fprintf(stderr, "c_api_test failed: %s (last_error: %s)\n", label, gm_last_error());
        exit(1);
    }
}

typedef struct {
    int moves, lines, quads, cubics, closes;
} visit_counts_t;

static void on_move(double x, double y, void *ud) {
    (void)x; (void)y;
    ((visit_counts_t *)ud)->moves++;
}
static void on_line(double x, double y, void *ud) {
    (void)x; (void)y;
    ((visit_counts_t *)ud)->lines++;
}
static void on_quad(double cx, double cy, double x, double y, void *ud) {
    (void)cx; (void)cy; (void)x; (void)y;
    ((visit_counts_t *)ud)->quads++;
}
static void on_cubic(double c1x, double c1y, double c2x, double c2y, double x, double y, void *ud) {
    (void)c1x; (void)c1y; (void)c2x; (void)c2y; (void)x; (void)y;
    ((visit_counts_t *)ud)->cubics++;
}
static void on_close(void *ud) {
    ((visit_counts_t *)ud)->closes++;
}

static void check_variable_font(const char *path) {
    gm_font_t *font = gm_font_open(path);
    require(font && gm_font_axis_count(font) == 2 && !*gm_last_error(), "open variable font");
    gm_axis_t axis;
    require(gm_font_axis(font, 0, &axis) && strcmp(axis.tag, "wght") == 0 && !axis.hidden && axis.name_id == 256 &&
            axis.minimum == 100 && axis.default_value == 400 && axis.maximum == 1000, "weight axis");
    require(gm_font_axis(font, 1, &axis) && strcmp(axis.tag, "wdth") == 0 && !axis.hidden && axis.name_id == 257 &&
            axis.minimum == 75 && axis.default_value == 100 && axis.maximum == 125, "width axis");
    require(!gm_font_axis(font, 0, NULL) && !gm_font_axis(NULL, 0, &axis) &&
            !gm_font_axis(font, SIZE_MAX, &axis) && *gm_last_error() &&
            strcmp(axis.tag, "wdth") == 0 && axis.maximum == 125, "axis errors preserve output");

    double location[] = {700, 100};
    require(gm_font_normalize(font, location, 2, location) && location[0] == 0.25 && location[1] == 0,
            "normalize in place with avar");
    const double fractional[] = {600, 81};
    require(gm_font_normalize(font, fractional, 2, location) &&
            location[0] == 1.0 / 6 && location[1] == -19.0 / 25, "no intermediate grid rounding");
    const double clipped[] = {-10, 200}, invalid[] = {400, NAN}, infinite[] = {INFINITY, 100};
    require(gm_font_normalize(font, clipped, 2, location) && location[0] == -1 && location[1] == 1,
            "clamp to axis bounds");
    require(!gm_font_normalize(font, clipped, 2, NULL) && !gm_font_normalize(NULL, clipped, 2, location) &&
            !gm_font_normalize(font, NULL, 2, location) && !gm_font_normalize(font, clipped, 1, location) &&
            !gm_font_normalize(font, clipped, SIZE_MAX, location) &&
            !gm_font_normalize(font, infinite, 2, location) && !gm_font_normalize(font, invalid, 2, location) &&
            *gm_last_error() && location[0] == -1 && location[1] == 1, "normalization errors preserve output");

    uint32_t gid = 0;
    require(gm_font_lookup(font, 0x49, &gid) && gid == 1 && !gm_font_outline(font, gid) &&
            *gm_last_error(), "variable glyph requires a location");
    const double origin[] = {400, 100}, peak[] = {800, 112.5}, low[] = {0, 50};
    double advance = 0;
    require(gm_font_advance_at(font, gid, peak, 2, &advance) && advance == 470, "unhinted advance");
    require(!gm_font_advance_at(NULL, gid, peak, 2, &advance) &&
            !gm_font_advance_at(font, gid, peak, 2, NULL) &&
            !gm_font_advance_at(font, gid, peak, 1, &advance) &&
            !gm_font_advance_at(font, UINT32_MAX, peak, 2, &advance) &&
            !gm_font_advance_at(font, gid, invalid, 2, &advance) &&
            *gm_last_error() && advance == 470, "preserve advance on failure");
    require(!gm_font_outline_at(NULL, gid, peak, 2) && !gm_font_outline_at(font, UINT32_MAX, peak, 2) &&
            !gm_font_outline_at(font, gid, NULL, 2) && !gm_font_outline_at(font, gid, peak, 1) &&
            !gm_font_outline_at(font, gid, invalid, 2) && *gm_last_error(), "reject invalid instance inputs");
    gm_outline_t *base = gm_font_outline_at(font, gid, origin, 2);
    gm_outline_t *tent = gm_font_outline_at(font, gid, peak, 2);
    gm_outline_t *shifted = gm_font_outline_at(font, gid, low, 2);
    gm_outline_t *pair = gm_font_outline_at(font, 2, peak, 2);
    gm_font_free(font);
    double xmin, xmax, ymax;
    require(gm_outline_bounds(base, &xmin, NULL, &xmax, &ymax) && xmin == 40 && xmax == 240 && ymax == 500,
            "default outline survives font release");
    require(gm_outline_bounds(tent, &xmin, NULL, &xmax, &ymax) && xmin == 40 && xmax == 310 && ymax == 560,
            "intermediate tuple peak");
    require(gm_outline_bounds(shifted, &xmin, NULL, &xmax, &ymax) && xmin == 52 && xmax == 252 && ymax == 500,
            "clamped phantom shift");
    require(gm_outline_bounds(pair, &xmin, NULL, &xmax, &ymax) && xmin == 44 && xmax == 854 && ymax == 570,
            "varied composite");
    gm_outline_free(pair);
    gm_outline_free(shifted);
    gm_outline_free(tent);
    gm_outline_free(base);
}

static gm_outline_t *master(double x, double y) {
    gm_outline_t *m = gm_outline_new(1000);
    require(m && gm_outline_move_to(m, 0, 0) && gm_outline_line_to(m, 1, x + y) &&
            gm_outline_line_to(m, 0, 50) && gm_outline_line_to(m, -1, -x) && gm_outline_close(m),
            "create join master");
    return m;
}

static void check_joins(void) {
    gm_outline_t *a = master(-2, 0), *b = master(2, 0), *d = master(6, 16);
    gm_join_summary_t summary;
    gm_join_finding_t issue = {0};
    require(gm_audit_joins(a, b, b, d, 0.5, 16, &summary, NULL, 0) && summary.findings == 1 &&
            summary.outside_corners == 3 && !summary.stationary_corners && !summary.within, "join counts");
    issue.segment = 7;
    summary.findings = 11;
    require(!gm_audit_joins(a, b, b, d, 0.5, 16, &summary, &issue, 0) &&
            !gm_audit_joins(a, b, b, d, 0.5, 16, &summary, NULL, 1) &&
            !gm_audit_joins(a, b, b, d, 0.5, 16, NULL, &issue, 1) &&
            !gm_audit_joins(a, b, b, d, NAN, 16, &summary, &issue, 1) &&
            !gm_audit_joins(a, b, b, d, -1, 16, &summary, &issue, 1) &&
            !gm_audit_joins(a, b, b, d, 1, 65, &summary, &issue, 1) &&
            !gm_audit_joins(a, b, NULL, d, 1, 16, &summary, &issue, 1) &&
            issue.segment == 7 && summary.findings == 11, "join failures preserve both outputs");
    require(gm_audit_joins(a, b, b, d, 0.5, 16, &summary, &issue, 1) && summary.findings == 1 &&
            issue.segment == 0 && issue.contour == 0 && issue.fault == GM_JOIN_KINK &&
            issue.u.lower == 0.25 && issue.u.upper == 0.25 && issue.v.lower == 0.25 && issue.v.upper == 0.25 &&
            issue.peak_tangent.lower == 1 && issue.peak_tangent.upper == 1, "interior join peak");
    require(gm_audit_joins(a, b, b, d, 1, 64, &summary, &issue, 1) && summary.findings == 0 &&
            summary.within == 1, "threshold equality");
    require(gm_outline_move_to(d, 0, 0) && !gm_audit_joins(a, b, b, d, 1, 16, &summary, NULL, 0),
            "open contour");
    gm_outline_free(a);
    gm_outline_free(b);
    gm_outline_free(d);
}

int main(int argc, char **argv) {
    check_joins();
    /* 1. Custom outline builder + geometry + boolean + offset + SDF. */
    gm_outline_t *sq1 = gm_outline_new(1000);
    require(sq1 != NULL, "create outline");
    require(gm_outline_move_to(sq1, 0, 0), "move_to");
    require(gm_outline_line_to(sq1, 10, 0), "line_to 1");
    require(gm_outline_line_to(sq1, 10, 10), "line_to 2");
    require(gm_outline_line_to(sq1, 0, 10), "line_to 3");
    require(gm_outline_close(sq1), "close");
    require(gm_outline_contour_count(sq1) == 1 && gm_outline_units_per_em(sq1) == 1000, "outline stats");

    double xmin, ymin, xmax, ymax, area;
    require(gm_outline_bounds(sq1, &xmin, &ymin, &xmax, &ymax), "bounds");
    require(xmin == 0 && ymin == 0 && xmax == 10 && ymax == 10, "square bounds");
    require(gm_outline_area(sq1, &area) && fabs(area - 100.0) < 1e-9, "square area");

    gm_outline_t *sq2 = gm_outline_transform(sq1, 1, 0, 0, 1, 13, 0);
    require(sq2 != NULL, "transform");
    gm_shape_key_t key_a, key_b;
    require(gm_outline_shape_key(sq1, &key_a) && gm_outline_shape_key(sq2, &key_b) &&
                strlen(key_a.sha256) == 64 && strcmp(key_a.sha256, key_b.sha256) == 0 &&
                key_a.symmetries == 8 && key_a.primitives == 4, "affine shape key");
    gm_shape_match_t match;
    require(gm_match_shapes(sq1, sq2, &match) && match.count == 8 &&
                match.dx.lower == 13 && match.dx.upper == 13, "square translation");
    require(!gm_match_shapes(sq1, NULL, &match) && match.count == 8 &&
                !gm_outline_shape_key(sq1, NULL), "preserve output on error");
    gm_area_level_t level;
    require(gm_area_level(sq1, sq2, sq2, sq1, SIZE_MAX, 100, 0, &level) &&
                level.relation == GM_AREA_EQUAL && level.attained, "area under translation");
    gm_outline_t *opposite = gm_outline_transform(sq1, -2, 0, 0, -2, 0, 0);
    require(opposite && gm_area_level(sq1, opposite, sq1, opposite, 0, 0, 64, &level) &&
                level.relation == GM_AREA_TOUCHES_FROM_ABOVE && level.attained &&
                level.u.lower == 1.0 / 3 && level.u.upper == nextafter(1.0 / 3, INFINITY),
            "area collapse between samples");
    require(!gm_area_level(NULL, sq1, sq1, sq1, 0, 0, 0, &level) &&
                !gm_area_level(sq1, sq1, sq1, sq1, 1, 0, 0, &level) &&
                !gm_area_level(sq1, sq1, sq1, sq1, 0, NAN, 0, &level) &&
                !gm_area_level(sq1, sq1, sq1, sq1, 0, 0, 65, &level) &&
                !gm_area_level(sq1, sq1, sq1, sq1, 0, 0, 0, NULL) &&
                level.relation == GM_AREA_TOUCHES_FROM_ABOVE && level.u.lower == 1.0 / 3,
            "failed area query preserves output");
    gm_area_extrema_t extremes;
    require(gm_area_extrema(sq1, opposite, sq1, opposite, SIZE_MAX, 24, &extremes) &&
                extremes.minimum.lower == 0 && extremes.minimum.upper == 0 &&
                extremes.maximum.lower == 400 && extremes.maximum.upper == 400, "area extrema");
    require(!gm_area_extrema(sq1, NULL, sq1, opposite, 0, 24, &extremes) &&
                !gm_area_extrema(sq1, sq1, sq1, opposite, 0, 65, &extremes) &&
                extremes.maximum.lower == 400, "failed extrema preserve output");
    gm_outline_free(opposite);
    gm_sweep_result_t sweep;
    require(gm_sweep_clearance(sq1, sq1, sq2, sq2, 0, &sweep) && sweep.target_met &&
                sweep.distance.lower == 3 && sweep.distance_squared.upper == 9, "stationary sweep");
    require(!gm_sweep_clearance(sq1, sq1, sq2, sq2, NAN, &sweep) &&
                !gm_sweep_clearance(NULL, sq1, sq2, sq2, 1, &sweep) && sweep.distance.lower == 3,
            "failed sweep preserves output");
    gm_outline_t *start = gm_outline_transform(sq1, 1, 0, 0, 1, 0, 20);
    gm_outline_t *end = gm_outline_transform(sq1, 1, 0, 0, 1, 30, -10);
    require(start && end && gm_sweep_clearance(sq1, sq1, start, end, 0, &sweep) && sweep.target_met &&
                sweep.distance.upper == 0 && sweep.witness_axis.lower == 1.0 / 3.0 &&
                sweep.witness_axis.upper == nextafter(1.0 / 3.0, INFINITY), "isolated contact");
    gm_contact_result_t contact;
    require(gm_first_contact(sq1, sq1, start, end, 0, 0, &contact) && contact.target_met &&
                contact.decision == GM_CONTACT_WITHIN && contact.safe_before == 1.0 / 3.0 &&
                contact.first_axis.upper == nextafter(1.0 / 3.0, INFINITY), "first contact rounding");
    require(gm_first_contact(sq1, sq1, sq2, sq2, 2, 0, &contact) && contact.target_met &&
                contact.decision == GM_CONTACT_CLEAR && contact.safe_before == 1, "separated throughout");
    require(!gm_first_contact(sq1, sq1, sq2, sq2, NAN, 0, &contact) &&
                !gm_first_contact(sq1, sq1, sq2, sq2, -1, 0, &contact) &&
                !gm_first_contact(sq1, sq1, sq2, sq2, 0, INFINITY, &contact) &&
                !gm_first_contact(NULL, sq1, sq2, sq2, 0, 0, &contact) &&
                !gm_first_contact(sq1, sq1, sq2, sq2, 0, 0, NULL) && contact.decision == GM_CONTACT_CLEAR,
            "invalid first contact preserves output");
    gm_outline_free(start);
    gm_outline_free(end);
    gm_ink_result_t ink;
    gm_ink_window_t clip = {5, 0, 15, 10};
    require(gm_compare_ink(sq1, sq2, &clip, 0, &ink) && ink.target_met, "ink window");
    require(ink.removed.lower == 50 && ink.added.upper == 20 && ink.changed.lower == 70 &&
                ink.iou.upper == 0 && ink.dice.upper == 0, "local ink difference");
    clip.xmax = NAN;
    require(!gm_compare_ink(sq1, sq2, &clip, 1, &ink) && *gm_last_error() && ink.changed.lower == 70,
            "invalid window preserves output");
    require(!gm_compare_ink(sq1, sq2, NULL, INFINITY, &ink) && !gm_compare_ink(sq1, sq2, NULL, 1, NULL),
            "reject nonfinite tolerance and missing output");
    gm_outline_t *cap = gm_outline_new(1000);
    require(cap && gm_outline_move_to(cap, 0, 0) && gm_outline_quad_to(cap, 1, 2, 2, 0), "build cap");
    require(!gm_compare_ink(cap, cap, NULL, 0, &ink), "reject unfinished contours");
    require(!gm_outline_shape_key(cap, &key_b), "reject incomplete shape");
    require(gm_outline_close(cap) && gm_compare_ink(cap, cap, NULL, 0, &ink) && ink.target_met &&
                ink.left.lower == 4.0 / 3.0 && ink.left.upper == nextafter(4.0 / 3.0, INFINITY) &&
                ink.changed.upper == 0 && ink.iou.lower == 1, "outward rational area conversion");
    require(gm_match_shapes(sq1, cap, &match) && match.count == 0, "distinct drawings");
    gm_outline_free(cap);
    double lo, hi, y;
    int overlapping = 1;
    require(gm_curve_distance(sq1, sq2, 1e-3, &lo, &hi) && fabs(lo - 3.0) < 1e-6 && fabs(hi - 3.0) < 1e-6,
            "curve distance");
    require(gm_fill_distance(sq1, sq2, 1e-3, &lo, &hi, &overlapping) && !overlapping && fabs(lo - 3.0) < 1e-6,
            "fill distance");
    require(gm_horizontal_distance(sq1, sq2, 1e-3, &lo, &hi, &y) && fabs(lo - 3.0) < 1e-6, "horizontal distance");
    require(gm_hausdorff_distance(sq1, sq2, 1e-3, &lo, &hi) && fabs(lo - 13.0) < 1e-3, "hausdorff distance");

    gm_outline_t *off = gm_outline_offset(sq1, 2.0, GM_JOIN_MITER, GM_DIRECTION_TRUETYPE, 1.0 / 32.0, 4.0);
    require(off != NULL && gm_outline_area(off, &area) && fabs(area - 196.0) < 1e-6, "offset miter area 196");

    gm_outline_t *uni = gm_outline_combine(sq1, off, GM_BOOL_UNITE, GM_DIRECTION_TRUETYPE, 1.0 / 64.0);
    require(uni != NULL && gm_outline_area(uni, &area) && fabs(area - 196.0) < 1e-6, "boolean union");

    /* 2. FastOutline interactive queries + SDF rendering. */
    gm_fast_outline_t *fast = gm_fast_outline_new(sq1);
    require(fast != NULL, "fast outline");
    require(gm_fast_contains(fast, 5.0, 5.0) == 1 && gm_fast_contains(fast, 15.0, 5.0) == 0, "fast contains");
    double sd = 0;
    require(gm_fast_signed_distance(fast, 3.0, 5.0, &sd) && fabs(sd + 3.0) < 1e-9, "signed distance inside");
    float pixels[16 * 16];
    require(gm_fast_render_sdf(fast, -2.0, -2.0, 12.0, 12.0, 16, 16, pixels), "render sdf");
    /* Center pixel is well inside the square (< 0); corner pixel is outside (> 0). */
    require(pixels[8 * 16 + 8] < -2.0f && pixels[0] > 1.0f, "sdf pixel signs");

    float guarded[6] = {11, 22, 33, 44, 55, 66};
    require(!gm_fast_render_sdf_into(fast, 0, 0, 10, 10, 2, 2, guarded + 1, 3) && *gm_last_error(),
            "reject short buffer");
    require(guarded[1] == 22 && guarded[4] == 55, "failed render must not change the buffer");
    require(!gm_fast_render_sdf_into(fast, 0, 0, 10, 10, INT_MAX, INT_MAX, guarded, SIZE_MAX),
            "reject excessive pixel count");
    require(gm_fast_render_sdf_into(fast, 0, 0, 10, 10, 2, 2, guarded + 1, 4) && !*gm_last_error(),
            "render with exact capacity");
    require(guarded[0] == 11 && guarded[5] == 66 && guarded[1] < 0 && guarded[4] < 0, "SDF guard values");
    require(!gm_fast_contains(fast, NAN, 0) && *gm_last_error(), "non-finite query");
    require(!gm_fast_contains(fast, 15, 0) && !*gm_last_error(), "outside is a valid result");

    /* 3. Error reporting on invalid font path. */
    require(gm_font_open("/nonexistent/path/font.ttf") == NULL && strlen(gm_last_error()) > 0, "error reported");

    gm_fast_outline_free(fast);
    gm_outline_free(uni);
    gm_outline_free(off);
    gm_outline_free(sq2);
    gm_outline_free(sq1);

    /* 4. Real font test if font path is passed. */
    if (argc > 1) {
        gm_font_t *font = gm_font_open(argv[1]);
        require(font != NULL, "open font");
        require(gm_font_units_per_em(font) == 2048 && gm_font_glyph_count(font) > 1000, "font header");
        require(gm_font_axis_count(NULL) == 0 && *gm_last_error() &&
                gm_font_axis_count(font) == 0 && !*gm_last_error(), "static font has no variation axes");
        const double weight = 400;
        require(!gm_font_outline_at(font, 0, &weight, 1) && *gm_last_error(), "reject static variation request");
        uint32_t gid = 0;
        require(gm_font_lookup(font, 0x00D6u, &gid) && gid == 152, "lookup Ö");
        gm_outline_t *o = gm_font_outline(font, gid);
        require(o != NULL && gm_outline_contour_count(o) == 4, "outline contours");
        visit_counts_t vc = {0, 0, 0, 0, 0};
        gm_path_sink_t sink = {on_move, on_line, on_quad, on_cubic, on_close};
        require(gm_outline_visit(o, &sink, &vc) && vc.moves == 4 && vc.closes == 4 && (vc.lines + vc.quads) == 24,
                "visit Ö");
        require(gm_outline_area(o, &area) && fabs(area - (10417531.0 / 12.0)) < 1e-3, "Ö area");
        gm_outline_free(o);
        gm_font_free(font);
    }
    if (argc > 2)
        check_variable_font(argv[2]);
    return 0;
}
