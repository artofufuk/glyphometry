#include <glyphometry/typeface.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%d %s (%s)\n", __LINE__, #expr, gm_last_error()); exit(1); \
} } while (0)

int main(void) {
    const gm_typeface_options_t config = {"Kesit", "Kesit-Regular", 1000, 800, -200, 0};
    gm_outline_t *path = gm_outline_new(1000);
    gm_outline_t *empty = gm_outline_new(1000);
    const gm_letter_t letters[] = {{0x130, 300, path}, {32, 250, empty}};
    const gm_anchor_t nodes[] = {
        {{50, 0}, {0, 0}, {0, 0}, 1}, {{50, 700}, {0, 0}, {0, 0}, 1},
        {{250, 700}, {0, 0}, {0, 0}, 1}, {{250, 0}, {0, 0}, {0, 0}, 1}
    };
    CHECK(path && empty && gm_outline_append_anchors(path, nodes, 4));
    gm_cancel_t *cancel = gm_cancel_new();
    CHECK(cancel);
    gm_cancel_request(cancel);
    CHECK(!gm_typeface_compile(&config, letters, 2, cancel));
    gm_cancel_free(cancel);
    CHECK(!gm_typeface_compile(NULL, letters, 2, NULL));
    CHECK(!gm_typeface_compile(&config, NULL, 2, NULL));
    gm_typeface_t *type = gm_typeface_compile(&config, letters, 2, NULL);
    CHECK(type);
    CHECK(gm_outline_move_to(path, 0, 0));
    CHECK(!gm_typeface_compile(&config, letters, 2, NULL));
    gm_outline_free(path);
    gm_outline_free(empty);
    gm_letter_report_t r;
    CHECK(gm_typeface_report(type, 0, &r) && r.scalar == 32 && r.stored == 0);
    CHECK(gm_typeface_report(type, 1, &r) && r.scalar == 0x130 && r.advance == 300);
    CHECK(r.source_area.lower == -140000 && r.output_area.upper == -140000);
    CHECK(r.segments == 4 && r.pieces == 4 && r.stored == 4 && r.implied == 0);
    CHECK(r.peak_squared.upper == 0 && r.mean_squared.upper == 0);
    CHECK(r.fill_change_upper == 0);
    CHECK(!gm_typeface_report(type, 2, &r) && r.advance == 300);
    CHECK(!gm_typeface_data(type, NULL));
    CHECK(strlen(gm_typeface_sha256(type)) == 64);
    size_t size = 0;
    const uint8_t *data = gm_typeface_data(type, &size);
    CHECK(data && size > 0);
    gm_font_t *opened = gm_font_open_bytes(data, size);
    CHECK(opened);
    gm_typeface_free(type);
    uint32_t gid = 0;
    CHECK(gm_font_glyph_count(opened) == 3 && gm_font_lookup(opened, 0x130, &gid) && gid == 2);
    gm_font_free(opened);
    gm_typeface_free(NULL);
    return 0;
}
