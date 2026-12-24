#include "zip_writer.hpp"

#include "crc32.hpp"

#include <limits>
#include <span>
#include <stdexcept>
#include <utility>

namespace glyphometry::detail {
namespace {

constexpr std::uint32_t local_signature = 0x04034B50, directory_signature = 0x02014B50, end_signature = 0x06054B50;
constexpr std::uint16_t version_needed = 20;                  // 2.0
constexpr std::uint16_t version_made_by = 3 << 8 | 20;        // Unix, 2.0
constexpr std::uint16_t utf8_names = 0x0800, stored = 0;
constexpr std::uint16_t midnight = 0, first_of_january_1980 = 0x0021;
constexpr std::uint32_t regular_file = 0100644u << 16;

constexpr std::size_t max_u16 = std::numeric_limits<std::uint16_t>::max();
constexpr std::size_t max_u32 = std::numeric_limits<std::uint32_t>::max();

} // namespace

void ZipWriter::u16(std::uint32_t v) {
    bytes_.push_back(static_cast<std::uint8_t>(v));
    bytes_.push_back(static_cast<std::uint8_t>(v >> 8));
}

void ZipWriter::u32(std::uint32_t v) {
    u16(v);
    u16(v >> 16);
}

void ZipWriter::text(std::string_view v) { bytes_.insert(bytes_.end(), v.begin(), v.end()); }

std::uint32_t ZipWriter::position(const char *overflow) const {
    if (bytes_.size() > max_u32)
        throw std::runtime_error(overflow);
    return static_cast<std::uint32_t>(bytes_.size());
}

void ZipWriter::common(const Entry &entry) {
    u16(version_needed);
    u16(utf8_names);
    u16(stored);
    u16(midnight);
    u16(first_of_january_1980);
    u32(entry.crc);
    u32(entry.size); // compressed
    u32(entry.size); // uncompressed
    u16(static_cast<std::uint32_t>(entry.path.size()));
    u16(0); // extra field length
}

void ZipWriter::add(std::string_view path, std::string_view data) {
    if (entries_.size() == max_u16)
        throw std::runtime_error("ZIP32 entry count limit exceeded");
    if (path.size() > max_u16 || data.size() > max_u32)
        throw std::runtime_error("ZIP32 size limit exceeded");
    const std::span contents(reinterpret_cast<const std::uint8_t *>(data.data()), data.size());
    entries_.push_back({std::string(path), crc32(contents), static_cast<std::uint32_t>(data.size()),
                        position("ZIP32 size limit exceeded")});
    u32(local_signature);
    common(entries_.back());
    text(path);
    text(data);
}

std::vector<std::uint8_t> ZipWriter::finish() {
    const auto start = position("ZIP32 central directory offset overflow");
    for (const auto &entry : entries_) {
        u32(directory_signature);
        u16(version_made_by);
        common(entry);
        u16(0); // comment length
        u16(0); // disk number
        u16(0); // internal attributes
        u32(regular_file);
        u32(entry.offset);
        text(entry.path);
    }
    const auto size = position("ZIP32 central directory size overflow") - start;
    const auto count = static_cast<std::uint32_t>(entries_.size());
    u32(end_signature);
    u16(0); // this disk
    u16(0); // disk with the directory
    u16(count); // files on this disk
    u16(count);
    u32(size);
    u32(start);
    u16(0); // comment length
    entries_.clear();
    return std::exchange(bytes_, {});
}

} // namespace glyphometry::detail
