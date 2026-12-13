#pragma once

#include "transport.hpp"
#include <glyphometry/font.hpp>
#include <map>
#include <string>

namespace glyphometry::mcp {
using Fonts = std::map<std::string, Font>;
struct Report {
    boost::json::object fields;
    std::string markdown;
    std::vector<std::uint8_t> ttf;
    std::vector<std::uint8_t> ufo{}, png{};
    std::string svg{}, project{};
};

boost::json::array catalogue();
Report run(const Fonts &fonts, std::string_view name, const boost::json::object &args, std::stop_token stop);
boost::json::object result(const Report &report);
}
