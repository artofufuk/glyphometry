#pragma once

#include "sfnt_reader.hpp"
#include <array>
#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace glyphometry::sfnt {

struct TableRecord {
    std::uint32_t tag, offset, length;
};

class Directory {
  public:
    std::span<const TableRecord> records() const {
        return {large_ ? large_.get() : local_.data(), count_};
    }
    Directory(Bytes header, std::size_t file_size);
    [[nodiscard]] const TableRecord *find(std::string_view name) const;
    [[nodiscard]] bool contains(std::string_view name) const { return find(name) != nullptr; }
    [[nodiscard]] const TableRecord &require(std::string_view name) const;

  private:
    std::array<TableRecord, 32> local_;
    std::unique_ptr<TableRecord[]> large_;
    std::size_t count_;
};

inline constexpr std::size_t max_font_bytes = 128 * 1024 * 1024;

struct Snapshot {
    std::unique_ptr<std::uint8_t[]> storage;
    std::size_t size;
    Bytes bytes() const { return {{storage.get(), size}}; }
};

Snapshot copy_font(std::span<const std::uint8_t> bytes);
Snapshot load_font(const std::filesystem::path &path);

} // namespace glyphometry::sfnt
