#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace glyphometry::tyq {
inline std::string read_bytes(const std::filesystem::path &path, std::size_t limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(limit))
        throw std::invalid_argument("Input missing, empty or over size limit");
    std::string data(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    file.read(data.data(), static_cast<std::streamsize>(size));
    if (!file.good() || file.peek() != std::char_traits<char>::eof() || file.bad())
        throw std::runtime_error("Incomplete or changing input");
    return data;
}
} // namespace glyphometry::tyq
