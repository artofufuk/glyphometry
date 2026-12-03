#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

namespace glyphometry::sfnt {

[[noreturn]] inline void invalid(const std::string& why) {
    throw std::runtime_error("Invalid OpenType font: " + why);
}

struct Bytes {
    std::span<const std::uint8_t> data;
    std::size_t size() const { return data.size(); }

    void require(std::size_t offset, std::size_t length) const {
        if (offset > size() || length > size() - offset) invalid("truncated table");
    }
    Bytes slice(std::size_t offset, std::size_t length) const {
        require(offset, length);
        return {data.subspan(offset, length)};
    }
    Bytes tail(std::size_t offset) const {
        require(offset, 0);
        return {data.subspan(offset)};
    }
    std::uint8_t u8(std::size_t p) const {
        require(p, 1);
        return data[p];
    }
    std::uint16_t u16(std::size_t p) const {
        require(p, 2);
        return static_cast<std::uint16_t>((data[p] << 8) | data[p + 1]);
    }
    std::int16_t i16(std::size_t p) const { return static_cast<std::int16_t>(u16(p)); }
    std::uint32_t u24(std::size_t p) const {
        return (std::uint32_t(u16(p)) << 8) | u8(p + 2);
    }
    std::uint32_t u32(std::size_t p) const {
        return (std::uint32_t(u16(p)) << 16) | u16(p + 2);
    }
    std::string string(std::size_t p, std::size_t n) const {
        require(p, n);
        return {reinterpret_cast<const char*>(data.data() + p), n};
    }
};

struct Cursor {
    Bytes bytes;
    std::size_t pos = 0;
    std::uint8_t u8() { const auto v = bytes.u8(pos); ++pos; return v; }
    std::int8_t i8() { return static_cast<std::int8_t>(u8()); }
    std::uint16_t u16() { const auto v = bytes.u16(pos); pos += 2; return v; }
    std::int16_t i16() { return static_cast<std::int16_t>(u16()); }
    void skip(std::size_t n) { bytes.require(pos, n); pos += n; }
};
}
