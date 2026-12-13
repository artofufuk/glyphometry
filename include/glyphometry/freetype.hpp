#pragma once

#include "font.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H

namespace glyphometry {

// Copy the decoded sfnt of a live FreeType face. The caller retains the
// face and must exclude concurrent access during this call. This imports
// the base font, without the current size, transform or instance settings.
[[nodiscard]] inline std::vector<std::uint8_t> sfnt_from_freetype(FT_Face face) {
    if (!face || face->face_index < 0 || !FT_IS_SFNT(face))
        throw std::invalid_argument("Expected an open FreeType sfnt face");
    FT_ULong size{};
    if (FT_Load_Sfnt_Table(face, 0, 0, nullptr, &size) || !size)
        throw Unsupported("FreeType could not provide the decoded sfnt size");
    if (size > 128u * 1024 * 1024)
        throw Unsupported("Decoded font exceeds size limit");
    std::vector<std::uint8_t> bytes(size);
    if (FT_Load_Sfnt_Table(face, 0, 0, bytes.data(), &size) || size != bytes.size())
        throw Unsupported("FreeType could not provide the complete sfnt");
    const auto first = FontFace::borrow(bytes);
    // FreeType can return a standalone reconstruction of a compressed
    // face. Only apply the collection index to an actual collection.
    if (first.face_count() > 1)
        return first.select(static_cast<unsigned>(face->face_index) & 0xffffu).standalone();
    return bytes;
}

// Use only when the caller knows the original container was WOFF2.
[[nodiscard]] inline std::vector<std::uint8_t> sfnt_from_woff2(FT_Face face) {
    return sfnt::normalize_woff2(sfnt_from_freetype(face));
}

} // namespace glyphometry
