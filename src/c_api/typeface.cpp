#include <glyphometry/typeface.h>
#include <glyphometry/typeface.hpp>

#include "internal.hpp"

struct gm_typeface {
    glyphometry::Typeface font;
};

namespace {
using namespace glyphometry;
using namespace glyphometry::binding;

std::string checked_string(const char *s, std::size_t limit) {
    if (s)
        for (std::size_t n = 0; n <= limit; ++n)
            if (s[n] == '\0')
                return {s, n};
    throw std::invalid_argument("Invalid or overlong font name");
}

gm_interval_t enclose(const Rational &value) {
    return {outward(value, false), outward(value, true)};
}
} // namespace

extern "C" {
gm_typeface_t *gm_typeface_compile(const gm_typeface_options_t *options, const gm_letter_t *letters,
                                    size_t count, const gm_cancel_t *cancel) {
    return invoke<gm_typeface_t *>([&] {
        if (!options || !letters || !count || count > 4096 || !std::isfinite(options->tolerance))
            throw std::invalid_argument("Invalid typeface arguments");
        const auto token = stop_token(cancel);
        TypefaceOptions config{checked_string(options->family, 120), checked_string(options->postscript_name, 63),
                              options->units_per_em, options->ascent, options->descent, Rational(options->tolerance)};
        std::vector<Letter> input;
        input.reserve(count);
        std::size_t left = 32768;
        for (size_t i = 0; i < count; ++i) {
            if (token.stop_requested())
                throw std::runtime_error("Typeface compilation cancelled");
            const auto &letter = letters[i];
            if (!letter.outline || letter.outline->open_contour)
                throw std::invalid_argument("Expected closed glyph outlines");
            for (const auto &c : letter.outline->outline.contours) {
                if (c.empty() || c.size() > left)
                    throw std::invalid_argument("Invalid source contour or segment count");
                left -= c.size();
            }
            input.push_back({letter.scalar, letter.advance, letter.outline->outline});
        }
        return new gm_typeface{compile_typeface(config, input, token)};
    });
}

void gm_typeface_free(gm_typeface_t *font) { delete font; }

const uint8_t *gm_typeface_data(const gm_typeface_t *font, size_t *size) {
    return invoke<const uint8_t *>([&] {
        if (!font || !size)
            throw std::invalid_argument("Expected a typeface and size output");
        *size = font->font.bytes.size();
        return font->font.bytes.data();
    });
}

const char *gm_typeface_sha256(const gm_typeface_t *font) {
    return invoke<const char *>([&] {
        if (!font)
            throw std::invalid_argument("Expected a typeface");
        return font->font.sha256.c_str();
    });
}

int gm_typeface_report(const gm_typeface_t *font, size_t index, gm_letter_report_t *out) {
    return invoke<int>([&] {
        if (!font || !out || index >= font->font.letters.size())
            throw std::invalid_argument("Invalid typeface report index or output");
        const auto &r = font->font.letters[index];
        *out = {r.scalar, r.advance, r.segments, r.pieces, r.stored, r.implied, enclose(r.source_area),
                enclose(r.output_area), {outward(r.error.lower2, false), outward(r.error.upper2, true)},
                enclose(r.error.mean2), r.error.contour, r.error.segment, enclose(r.error.parameter),
                outward(r.fill_change_upper, true)};
        return 1;
    });
}
}
