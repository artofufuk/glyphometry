#include <glyphometry/studio.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "%d %s (%s)\n", __LINE__, #test, gm_studio_error()); exit(1); \
} } while (0)

static gm_reply_t *call(gm_studio_t *s, const char *request) {
    gm_reply_t *reply = gm_studio_call(s, request, strlen(request));
    CHECK(reply);
    return reply;
}

int main(void) {
    gm_studio_t *s = gm_studio_new();
    CHECK(s);
    CHECK(!gm_studio_call(s, NULL, 0));
    CHECK(strlen(gm_studio_error()) != 0);
    CHECK(!gm_studio_call(s, "[", 1));
    gm_reply_t *tools = call(s, "{\"name\":\"list_tools\",\"arguments\":{}}");
    size_t n;
    CHECK(gm_reply_data(tools, GM_FIELDS, &n) && n > 1000);
    CHECK(!gm_reply_data(tools, GM_TTF, &n) && n == 0);
    gm_reply_free(tools);

    const char draw[] =
        "{\"name\":\"open_design\",\"arguments\":{\"family\":\"Trial\",\"postscriptName\":\"Trial-Regular\","
        "\"unitsPerEm\":1000,\"ascent\":800,\"descent\":-200,\"tolerance\":0,\"glyphs\":["
        "{\"codepoint\":73,\"advance\":280,\"contours\":[[[60,0],[60,700],[220,700],[220,0]]]}]}}";
    gm_reply_free(call(s, draw));
    gm_studio_cancel(s);
    gm_reply_t *proof = call(s, "{\"name\":\"proof_text\",\"arguments\":{\"text\":\"III\"}}");
    gm_reply_t *files = call(s, "{\"name\":\"export_design\",\"arguments\":{\"revision\":1}}");
    const uint8_t *ttf = gm_reply_data(files, GM_TTF, &n);
    CHECK(ttf && n > 300 && memcmp(ttf, "\0\1\0\0", 4) == 0);
    CHECK(gm_studio_bind(s, "test", ttf, n));
    CHECK(!gm_studio_bind(s, "test", ttf, n));
    CHECK(!gm_studio_bind(s, "../file", ttf, n));
    const uint8_t *ufo = gm_reply_data(files, GM_UFOZ, &n);
    CHECK(ufo && n > 30 && memcmp(ufo, "PK\3\4", 4) == 0);
    const uint8_t *project = gm_reply_data(files, GM_PROJECT, &n);
    gm_reply_t *copy = gm_studio_call(s, (const char *)project, n);
    CHECK(copy);
    gm_reply_free(copy);
    gm_reply_free(files);
    gm_reply_t *measured = call(s, "{\"name\":\"document_font\",\"arguments\":{\"font\":\"test\",\"codepoints\":[73]}}");
    gm_studio_free(s);
    CHECK(gm_reply_data(measured, GM_MARKDOWN, &n) && n > 100);
    gm_reply_free(measured);
    const uint8_t *png = gm_reply_data(proof, GM_PROOF_PNG, &n);
    CHECK(png && n > 32 && memcmp(png, "\211PNG", 4) == 0);
    CHECK(gm_reply_data(proof, GM_PROOF_SVG, &n) && n > 40);
    gm_reply_free(proof);
    gm_studio_free(NULL);
    gm_reply_free(NULL);
    return 0;
}
