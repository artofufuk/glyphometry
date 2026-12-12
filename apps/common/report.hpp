#pragma once

#include <glyphometry/font.hpp>
#include <boost/json.hpp>
#include <filesystem>
#include <string>
#include <string_view>

namespace glyphometry::cli {
namespace json = boost::json;
namespace fs = std::filesystem;

json::object scan(const fs::path &left, const fs::path &right);
json::object decision_json(const Result &result);
Outline read_outline(const fs::path &file);
Outline read_outline(const fs::path &file, std::string *source_sha256);
GlyphId select_glyph(const Font &font, const std::string &name);
Rational parse_rational(std::string_view input);
}
