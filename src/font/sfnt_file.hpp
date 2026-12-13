#pragma once

#include "sfnt_reader.hpp"
#include <filesystem>
#include <string_view>
#include <vector>

namespace glyphometry::sfnt {

struct TableRecord {
    std::uint32_t tag, offset, length;
};

class Directory {
  public:
    Directory(Bytes header, std::size_t file_size);
    [[nodiscard]] const TableRecord *find(std::string_view name) const;
    [[nodiscard]] bool contains(std::string_view name) const { return find(name) != nullptr; }
    [[nodiscard]] const TableRecord &require(std::string_view name) const;

  private:
    std::vector<TableRecord> records_;
};

std::vector<std::uint8_t> copy_font(std::span<const std::uint8_t> bytes);
std::vector<std::uint8_t> load_font(const std::filesystem::path &path);

} // namespace glyphometry::sfnt
