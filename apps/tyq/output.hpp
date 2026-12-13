#pragma once

#include <cstddef>
#include <filesystem>

namespace glyphometry::tyq {
// Publish only completed files. Refuse to replace any existing directory entry.
void save(const std::filesystem::path &path, const void *bytes, std::size_t size);
} // namespace glyphometry::tyq
