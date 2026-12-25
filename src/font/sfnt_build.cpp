#include "sfnt_build.hpp"

#include "sfnt_file.hpp"
#include "sfnt_layout.hpp"

#include <algorithm>

namespace glyphometry::sfnt {

using namespace detail;

std::vector<std::uint8_t> build_sfnt(std::uint32_t flavor, std::vector<TableBytes> tables) {
    if (tables.empty() || tables.size() > 4095)
        invalid("table count outside the sfnt search fields");
    const std::size_t header = sfnt_header_size + sfnt_record_size * tables.size();
    std::vector<std::uint8_t> out(header);
    std::vector<SfntRecord> records;
    records.reserve(tables.size());
    std::size_t adjustment = 0;
    for (const auto &[tag, data] : tables) {
        if (sfnt_padded(data.size()) > max_font_bytes - out.size())
            invalid("font exceeds the size limit");
        const auto offset = out.size();
        out.insert(out.end(), data.begin(), data.end());
        out.resize(sfnt_padded(out.size()));
        if (tag == 0x68656164 && data.size() >= 12) { // head
            adjustment = offset + 8;
            store_u32(out, adjustment, 0);
        }
        records.push_back({tag, sfnt_checksum(std::span(out).subspan(offset, data.size())),
                           static_cast<std::uint32_t>(offset), static_cast<std::uint32_t>(data.size())});
    }
    std::sort(records.begin(), records.end(), [](const auto &a, const auto &b) { return a.tag < b.tag; });
    store_sfnt_header(out, 0, flavor, static_cast<unsigned>(records.size()));
    for (std::size_t i = 0; i < records.size(); ++i)
        store_sfnt_record(out, sfnt_header_size + i * sfnt_record_size, records[i]);
    if (adjustment)
        store_u32(out, adjustment, sfnt_checksum_target - sfnt_checksum(out));
    return out;
}

} // namespace glyphometry::sfnt
