#pragma once

#include "big_endian.hpp"

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace glyphometry::detail {

// Appends the fields of an OpenType table. A value outside the range of its
// field throws std::invalid_argument instead of being cut off.
class TableWriter {
  public:
    [[nodiscard]] std::size_t size() const { return bytes_.size(); }
    [[nodiscard]] std::vector<std::uint8_t> take() { return std::move(bytes_); }

    void u8(std::uint64_t v) {
        require(v <= 0xFF, "uint8 field overflow");
        bytes_.push_back(static_cast<std::uint8_t>(v));
    }
    void u16(std::uint64_t v) {
        require(v <= 0xFFFF, "uint16 field overflow");
        append_u16(bytes_, static_cast<std::uint32_t>(v));
    }
    void u32(std::uint64_t v) {
        require(v <= 0xFFFFFFFF, "uint32 field overflow");
        append_u32(bytes_, static_cast<std::uint32_t>(v));
    }
    void i16(std::int64_t v) {
        require(v >= -0x8000 && v <= 0x7FFF, "int16 field overflow");
        append_u16(bytes_, static_cast<std::uint16_t>(v));
    }
    void i32(std::int64_t v) {
        require(v >= -0x80000000LL && v <= 0x7FFFFFFFLL, "int32 field overflow");
        append_u32(bytes_, static_cast<std::uint32_t>(v));
    }
    void i64(std::int64_t v) {
        append_u32(bytes_, static_cast<std::uint32_t>(static_cast<std::uint64_t>(v) >> 32));
        append_u32(bytes_, static_cast<std::uint32_t>(v));
    }
    void tag(std::string_view name) {
        require(name.size() == 4, "table tag must be 4 bytes");
        bytes_.insert(bytes_.end(), name.begin(), name.end());
    }
    void bytes(std::span<const std::uint8_t> v) { bytes_.insert(bytes_.end(), v.begin(), v.end()); }

  private:
    std::vector<std::uint8_t> bytes_;

    static void require(bool in_range, const char *message) {
        if (!in_range)
            throw std::invalid_argument(message);
    }
};

} // namespace glyphometry::detail
