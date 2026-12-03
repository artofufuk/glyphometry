#pragma once
#include <glyphometry/components.hpp>
#include <string_view>
namespace glyphometry::cli {
ComponentManifest parse_component_manifest(std::string_view text);
}
