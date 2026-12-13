#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(GLYPHOMETRY_STUDIO_EXPORTS)
#    define GM_STUDIO_API __declspec(dllexport)
#  else
#    define GM_STUDIO_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define GM_STUDIO_API __attribute__((visibility("default")))
#else
#  define GM_STUDIO_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gm_studio gm_studio_t;
typedef struct gm_reply gm_reply_t;

typedef enum gm_artifact {
    GM_FIELDS = 0, GM_MARKDOWN = 1, GM_TTF = 2, GM_UFOZ = 3,
    GM_PROJECT = 4, GM_PROOF_PNG = 5, GM_PROOF_SVG = 6
} gm_artifact_t;

/* Up to four projects per instance. Serialize calls to the same instance.
 * No file access. Input data is borrowed only for the duration of a call.
 * On failure the API returns NULL or 0, with a thread-local diagnostic. */
GM_STUDIO_API gm_studio_t *gm_studio_new(void);
GM_STUDIO_API void gm_studio_free(gm_studio_t *studio);
GM_STUDIO_API const char *gm_studio_error(void);
GM_STUDIO_API int gm_studio_bind(gm_studio_t *studio, const char *alias, const uint8_t *sfnt, size_t size);
/* UTF-8 request is a tools/call parameter object {name, arguments}.
 * Use {"name":"list_tools","arguments":{}} for the input schemas. */
GM_STUDIO_API gm_reply_t *gm_studio_call(gm_studio_t *studio, const char *request, size_t size);
/* May run concurrently with gm_studio_call. Keep the instance alive.
 * Cancellation is cooperative. A completed commit cannot be cancelled. */
GM_STUDIO_API void gm_studio_cancel(gm_studio_t *studio);
/* Borrowed bytes, never assume a trailing NUL. Absent slots give NULL
 * and size zero. Replies can outlive the originating instance. */
GM_STUDIO_API const uint8_t *gm_reply_data(const gm_reply_t *reply, gm_artifact_t slot, size_t *size);
GM_STUDIO_API void gm_reply_free(gm_reply_t *reply);

#ifdef __cplusplus
}
#endif
