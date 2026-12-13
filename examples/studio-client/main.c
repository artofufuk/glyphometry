#include <glyphometry/studio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A host supplies the recipe as UTF-8 and consumes the font and proof
 * directly from memory. These buffers remain owned by the job reply. */
static int render(gm_studio_t *session, const char *recipe, size_t length) {
    gm_reply_t *job = gm_studio_call(session, recipe, length);
    if (!job) {
        fprintf(stderr, "%s\n", gm_studio_error());
        return 1;
    }
    size_t bytes, image_bytes;
    const uint8_t *font = gm_reply_data(job, GM_TTF, &bytes);
    const uint8_t *image = gm_reply_data(job, GM_PROOF_PNG, &image_bytes);
    if (!font || !image) {
        fputs("Use a run_recipe job with font output and a proof.\n", stderr);
        gm_reply_free(job);
        return 1;
    }
    printf("font bytes %zu   preview bytes %zu\n", bytes, image_bytes);
    const int bound = gm_studio_bind(session, "proof", font, bytes);
    gm_reply_free(job);
    if (!bound) {
        fprintf(stderr, "%s\n", gm_studio_error());
        return 1;
    }

    const char measure[] =
        "{\"name\":\"document_font\",\"arguments\":{\"font\":\"proof\",\"codepoints\":[65,79,304]}}";
    gm_reply_t *metrics = gm_studio_call(session, measure, strlen(measure));
    if (!metrics) {
        fprintf(stderr, "%s\n", gm_studio_error());
        return 1;
    }
    size_t count;
    const uint8_t *text = gm_reply_data(metrics, GM_MARKDOWN, &count);
    const int failed = !text || fwrite(text, 1, count, stdout) != count;
    gm_reply_free(metrics);
    return failed;
}

int main(void) {
    const size_t cap = 1024u * 1024u;
    char *input = malloc(cap + 1);
    if (!input)
        return 1;
    const size_t n = fread(input, 1, cap + 1, stdin);
    gm_studio_t *session = gm_studio_new();
    const int failed = !session || ferror(stdin) || n > cap || render(session, input, n);
    gm_studio_free(session);
    free(input);
    return failed;
}
