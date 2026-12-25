#include "data_fork.hpp"

#include "big_endian.hpp"
#include "sfnt_file.hpp"
#include "sfnt_layout.hpp"

#include <algorithm>

// The resource file format of Inside Macintosh: More Macintosh Toolbox,
// pages 1-121 to 1-125.

namespace glyphometry::sfnt {
namespace {

constexpr std::uint32_t sfnt_type = 0x73666E74, collection = 0x74746366;
constexpr std::size_t header_size = 256;

std::vector<Bytes> font_resources(const Bytes &file) {
    const std::size_t data_at = file.u32(0), map_at = file.u32(4), data_size = file.u32(8), map_size = file.u32(12);
    const auto data = file.slice(data_at, data_size), map = file.slice(map_at, map_size);
    const auto types = map.tail(map.u16(24));
    // Both counts are stored less one, so 0xFFFF means none.
    const std::size_t type_count = (types.u16(0) + 1u) & 0xFFFF;
    std::vector<Bytes> fonts;
    for (std::size_t t = 0; t < type_count; ++t) {
        const auto type = 2 + t * 8;
        if (types.u32(type) != sfnt_type)
            continue;
        const std::size_t count = types.u16(type + 4) + std::size_t{1};
        const auto references = types.tail(types.u16(type + 6));
        for (std::size_t r = 0; r < count; ++r) {
            const std::size_t at = references.u24(r * 12 + 5);
            fonts.push_back(data.slice(at + 4, data.u32(at)));
        }
    }
    return fonts;
}

} // namespace

bool is_data_fork(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() < 12)
        return false;
    const auto data = detail::load_u32(bytes, 0), map = detail::load_u32(bytes, 4), size = detail::load_u32(bytes, 8);
    return data == header_size && size > 0 && map == data + size;
}

std::vector<std::uint8_t> decode_data_fork(std::span<const std::uint8_t> bytes) {
    using namespace detail;
    const Bytes file{bytes};
    if (file.size() > max_font_bytes)
        invalid("resource file exceeds the size limit");
    const auto fonts = font_resources(file);
    if (fonts.empty())
        invalid("resource file without sfnt fonts");
    if (fonts.size() == 1)
        return {fonts[0].data.begin(), fonts[0].data.end()};

    std::vector<std::uint8_t> out;
    append_u32(out, collection);
    append_u32(out, 0x00010000);
    append_u32(out, static_cast<std::uint32_t>(fonts.size()));
    out.resize(out.size() + 4 * fonts.size());
    for (std::size_t f = 0; f < fonts.size(); ++f) {
        const auto start = out.size();
        if (sfnt_padded(fonts[f].size()) > max_font_bytes - start)
            invalid("fonts exceed the size limit");
        store_u32(out, 12 + 4 * f, static_cast<std::uint32_t>(start));
        out.insert(out.end(), fonts[f].data.begin(), fonts[f].data.end());
        out.resize(sfnt_padded(out.size()));
        // In a collection the offsets count from the start of the file.
        const std::size_t tables = fonts[f].u16(4);
        fonts[f].require(sfnt_header_size, tables * sfnt_record_size);
        for (std::size_t t = 0; t < tables; ++t) {
            const auto field = sfnt_header_size + t * sfnt_record_size + 8;
            const std::size_t offset = fonts[f].u32(field);
            fonts[f].require(offset, fonts[f].u32(field + 4));
            store_u32(out, start + field, static_cast<std::uint32_t>(start + offset));
        }
    }
    return out;
}

} // namespace glyphometry::sfnt
