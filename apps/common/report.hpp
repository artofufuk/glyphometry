#pragma once

#include <glyphometry/font.hpp>
#include <boost/json.hpp>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace glyphometry::cli {
namespace json = boost::json;
namespace fs = std::filesystem;

struct Scan {
    json::object report;
    std::map<std::size_t, std::string> previews;
};

Scan scan(const fs::path &left, const fs::path &right, bool with_previews);
json::object decision_json(const Result &result);
std::string html_report(const Scan &scan);
std::string svg_preview(const Outline &a, const Outline &b, const Result &result);
Outline read_outline(const fs::path &file);
Outline read_outline(const fs::path &file, std::string *source_sha256);
Rational parse_rational(std::string_view input);
}
