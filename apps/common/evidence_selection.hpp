#pragma once

#include "report.hpp"
#include <glyphometry/verifier.hpp>

#include <charconv>
#include <optional>
#include <stdexcept>

namespace glyphometry::cli {
inline GlyphId parse_gid(std::string_view text) {
    GlyphId id{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
    if (error != std::errc{} || end != text.data() + text.size())
        throw std::invalid_argument("Expected a decimal GID in [0, 65535]");
    return id;
}

inline verification::Selection select_outline(const fs::path &path, std::optional<GlyphId> gid) {
    verification::Selection selection;
    if (gid) {
        const Font font(path);
        selection.raw = font.outline(*gid);
        selection.source_sha256 = font.sha256();
        selection.glyph = std::to_string(*gid);
        selection.snapshot_method = "static-font-explicit-gid";
    } else {
        selection.raw = read_outline(path, &selection.source_sha256);
        selection.snapshot_method = "outline-json-schema-1";
    }
    return selection;
}
}
