#pragma once

#include "report.hpp"
#include <glyphometry/atlas.hpp>

namespace glyphometry::cli {

struct AtlasOutput {
    std::uint64_t padding{}, settings{};
    bool machine{}, ci{};
};

int print_atlas(const Font &font, const AtlasProfile &profile, std::string_view axis,
                json::object query, const AtlasOutput &options);

} // namespace glyphometry::cli
