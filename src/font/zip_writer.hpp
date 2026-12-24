#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry::detail {

// Writes a ZIP archive of uncompressed files. All files carry the same fixed
// date and permissions, so equal contents give equal archives. An archive
// beyond the limits of the format without its 64-bit extension throws
// std::runtime_error.
class ZipWriter {
  public:
    void add(std::string_view path, std::string_view data);
    [[nodiscard]] std::vector<std::uint8_t> finish();

  private:
    struct Entry {
        std::string path;
        std::uint32_t crc, size, offset;
    };
    std::vector<std::uint8_t> bytes_;
    std::vector<Entry> entries_;

    void u16(std::uint32_t v);
    void u32(std::uint32_t v);
    void text(std::string_view v);
    // The fields that a file has in front of its data and in the directory.
    void common(const Entry &entry);
    std::uint32_t position(const char *overflow) const;
};

} // namespace glyphometry::detail
