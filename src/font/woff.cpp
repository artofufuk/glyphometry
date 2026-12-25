#include "woff.hpp"

#include "deflate.hpp"
#include "sfnt_build.hpp"
#include "sfnt_file.hpp"

#include <algorithm>
#include <string>

namespace glyphometry::sfnt {
namespace {

constexpr std::uint32_t signature = 0x774F4646, collection = 0x74746366; // wOFF, ttcf
constexpr std::size_t header_size = 44, record_size = 20;

[[noreturn]] void bad(const std::string &why) { invalid("WOFF " + why); }

struct Range {
    std::size_t begin, end;
};

// The metadata and private blocks, which are not read.
void add_block(std::vector<Range> &ranges, const Bytes &file, std::size_t header_field, const char *name) {
    const std::size_t offset = file.u32(header_field), length = file.u32(header_field + 4);
    if (!offset && !length)
        return;
    if (!length || offset % 4 || offset > file.size() || length > file.size() - offset)
        bad(std::string(name) + " block outside the file");
    ranges.push_back({offset, offset + length});
}

} // namespace

bool is_woff(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= 4 && bytes[0] == 'w' && bytes[1] == 'O' && bytes[2] == 'F' && bytes[3] == 'F';
}

std::vector<std::uint8_t> decode_woff(std::span<const std::uint8_t> bytes) {
    const Bytes file{bytes};
    if (file.size() > max_font_bytes)
        bad("file exceeds the size limit");
    file.require(0, header_size);
    const auto flavor = file.u32(4);
    const std::size_t count = file.u16(12);
    if (file.u32(0) != signature)
        bad("signature");
    if (file.u32(8) != file.size())
        bad("length does not match the file");
    if (!count)
        bad("file without tables");
    if (file.u16(14) != 0)
        bad("reserved field");
    if (flavor == signature || flavor == collection)
        bad("flavor");
    file.require(header_size, count * record_size);

    std::vector<Range> ranges{{0, header_size + count * record_size}};
    std::vector<std::vector<std::uint8_t>> decoded(count);
    struct Source {
        std::size_t offset;
        TableBytes table;
    };
    std::vector<Source> sources;
    std::size_t total = 0;
    std::uint32_t previous = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = header_size + i * record_size;
        const auto tag = file.u32(at);
        const std::size_t offset = file.u32(at + 4), stored = file.u32(at + 8), length = file.u32(at + 12);
        if (i && tag <= previous)
            bad("table directory is not sorted by tag");
        previous = tag;
        if (offset % 4 || stored > length)
            bad("table record");
        if (length > max_font_bytes - total)
            bad("tables exceed the size limit");
        total += length;
        auto data = file.slice(offset, stored).data;
        ranges.push_back({offset, offset + stored});
        if (stored < length) {
            decoded[i] = deflate::decode_zlib(data, length);
            data = decoded[i];
        }
        sources.push_back({offset, {tag, data}});
    }
    add_block(ranges, file, 24, "metadata");
    add_block(ranges, file, 36, "private");
    std::sort(ranges.begin(), ranges.end(), [](const Range &a, const Range &b) { return a.begin < b.begin; });
    for (std::size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i].begin < ranges[i - 1].end)
            bad("tables overlap");

    std::stable_sort(sources.begin(), sources.end(),
                     [](const Source &a, const Source &b) { return a.offset < b.offset; });
    std::vector<TableBytes> tables;
    tables.reserve(count);
    for (const auto &source : sources)
        tables.push_back(source.table);
    return build_sfnt(flavor, std::move(tables));
}

} // namespace glyphometry::sfnt
