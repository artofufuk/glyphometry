#include <glyphometry/names.hpp>

#include "sfnt_reader.hpp"
#include "unicode.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <utility>

namespace glyphometry {
namespace {

using sfnt::Bytes;

enum Platform : unsigned { unicode = 0, macintosh = 1, windows = 3 };

struct Language {
    std::uint16_t code;
    char tag[4];
};

// The primary language of a Windows language ID, its low ten bits.
constexpr Language windows_languages[] = {
    {0x01, "ar"},  {0x02, "bg"},  {0x03, "ca"},  {0x04, "zh"},  {0x05, "cs"},  {0x06, "da"},  {0x07, "de"},
    {0x08, "el"},  {0x09, "en"},  {0x0A, "es"},  {0x0B, "fi"},  {0x0C, "fr"},  {0x0D, "he"},  {0x0E, "hu"},
    {0x0F, "is"},  {0x10, "it"},  {0x11, "ja"},  {0x12, "ko"},  {0x13, "nl"},  {0x14, "no"},  {0x15, "pl"},
    {0x16, "pt"},  {0x17, "rm"},  {0x18, "ro"},  {0x19, "ru"},  {0x1A, "hr"},  {0x1B, "sk"},  {0x1C, "sq"},
    {0x1D, "sv"},  {0x1E, "th"},  {0x1F, "tr"},  {0x20, "ur"},  {0x21, "id"},  {0x22, "uk"},  {0x23, "be"},
    {0x24, "sl"},  {0x25, "et"},  {0x26, "lv"},  {0x27, "lt"},  {0x28, "tg"},  {0x2A, "vi"},  {0x2B, "hy"},
    {0x2C, "az"},  {0x2D, "eu"},  {0x2E, "hsb"}, {0x2F, "mk"},  {0x32, "tn"},  {0x34, "xh"},  {0x35, "zu"},
    {0x36, "af"},  {0x37, "ka"},  {0x38, "fo"},  {0x39, "hi"},  {0x3A, "mt"},  {0x3B, "se"},  {0x3C, "ga"},
    {0x3E, "ms"},  {0x3F, "kk"},  {0x40, "ky"},  {0x41, "sw"},  {0x42, "tk"},  {0x43, "uz"},  {0x44, "tt"},
    {0x45, "bn"},  {0x46, "pa"},  {0x47, "gu"},  {0x48, "or"},  {0x49, "ta"},  {0x4A, "te"},  {0x4B, "kn"},
    {0x4C, "ml"},  {0x4D, "as"},  {0x4E, "mr"},  {0x4F, "sa"},  {0x50, "mn"},  {0x51, "bo"},  {0x52, "cy"},
    {0x53, "km"},  {0x54, "lo"},  {0x56, "gl"},  {0x57, "kok"}, {0x5A, "syr"}, {0x5B, "si"},  {0x5D, "iu"},
    {0x5E, "am"},  {0x61, "ne"},  {0x62, "fy"},  {0x63, "ps"},  {0x64, "fil"}, {0x65, "dv"},  {0x68, "ha"},
    {0x6A, "yo"},  {0x6C, "nso"}, {0x6D, "ba"},  {0x6E, "lb"},  {0x6F, "kl"},  {0x70, "ig"},  {0x78, "ii"},
    {0x7A, "arn"}, {0x7C, "moh"}, {0x7E, "br"},  {0x80, "ug"},  {0x81, "mi"},  {0x82, "oc"},  {0x83, "co"},
    {0x84, "gsw"}, {0x85, "sah"}, {0x87, "rw"},  {0x88, "wo"},  {0x8C, "prs"}};

// Mac language codes whose strings can be in Mac Roman.
constexpr Language mac_languages[] = {
    {0, "en"},  {1, "fr"},  {2, "de"},  {3, "it"},  {4, "nl"},  {5, "sv"},  {6, "es"},  {7, "da"},  {8, "pt"},
    {9, "no"},  {13, "fi"}, {15, "is"}, {16, "mt"}, {17, "tr"}, {18, "hr"}, {24, "lt"}, {25, "pl"}, {26, "hu"},
    {27, "et"}, {28, "lv"}, {30, "fo"}, {34, "nl"}, {35, "ga"}, {36, "sq"}, {37, "ro"}, {38, "cs"}, {39, "sk"},
    {40, "sl"}};

template <std::size_t N> std::string language_tag(const Language (&languages)[N], unsigned code) {
    const auto found = std::lower_bound(std::begin(languages), std::end(languages), code,
                                        [](const Language &l, unsigned c) { return l.code < c; });
    return found != std::end(languages) && found->code == code ? found->tag : "";
}

// Mac Roman from 0x80 on.
constexpr std::array<std::uint16_t, 128> mac_roman{
    0x00C4, 0x00C5, 0x00C7, 0x00C9, 0x00D1, 0x00D6, 0x00DC, 0x00E1, 0x00E0, 0x00E2, 0x00E4, 0x00E3, 0x00E5,
    0x00E7, 0x00E9, 0x00E8, 0x00EA, 0x00EB, 0x00ED, 0x00EC, 0x00EE, 0x00EF, 0x00F1, 0x00F3, 0x00F2, 0x00F4,
    0x00F6, 0x00F5, 0x00FA, 0x00F9, 0x00FB, 0x00FC, 0x2020, 0x00B0, 0x00A2, 0x00A3, 0x00A7, 0x2022, 0x00B6,
    0x00DF, 0x00AE, 0x00A9, 0x2122, 0x00B4, 0x00A8, 0x2260, 0x00C6, 0x00D8, 0x221E, 0x00B1, 0x2264, 0x2265,
    0x00A5, 0x00B5, 0x2202, 0x2211, 0x220F, 0x03C0, 0x222B, 0x00AA, 0x00BA, 0x03A9, 0x00E6, 0x00F8, 0x00BF,
    0x00A1, 0x00AC, 0x221A, 0x0192, 0x2248, 0x2206, 0x00AB, 0x00BB, 0x2026, 0x00A0, 0x00C0, 0x00C3, 0x00D5,
    0x0152, 0x0153, 0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0x00F7, 0x25CA, 0x00FF, 0x0178, 0x2044,
    0x20AC, 0x2039, 0x203A, 0xFB01, 0xFB02, 0x2021, 0x00B7, 0x201A, 0x201E, 0x2030, 0x00C2, 0x00CA, 0x00C1,
    0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF, 0x00CC, 0x00D3, 0x00D4, 0xF8FF, 0x00D2, 0x00DA, 0x00DB, 0x00D9,
    0x0131, 0x02C6, 0x02DC, 0x00AF, 0x02D8, 0x02D9, 0x02DA, 0x00B8, 0x02DD, 0x02DB, 0x02C7};

// The Mac Turkish encoding differs from Mac Roman in these places.
std::uint32_t mac_character(std::uint8_t byte, unsigned language) {
    constexpr unsigned turkish = 17;
    if (language == turkish)
        switch (byte) {
        case 0xDA: return 0x011E;
        case 0xDB: return 0x011F;
        case 0xDC: return 0x0130;
        case 0xDD: return 0x0131;
        case 0xDE: return 0x015E;
        case 0xDF: return 0x015F;
        default: break;
        }
    return byte < 0x80 ? byte : mac_roman[byte - 0x80];
}

std::optional<std::string> decode_utf16(Bytes data) {
    std::string out;
    for (std::size_t i = 0; i + 1 < data.size(); i += 2) {
        std::uint32_t c = data.u16(i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < data.size()) {
            const std::uint32_t low = data.u16(i + 2);
            if (low >= 0xDC00 && low < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            }
        }
        if (!detail::is_scalar(c))
            return std::nullopt;
        detail::append_utf8(out, c);
    }
    return out;
}

std::optional<std::string> decode(Bytes data, const FontName &name) {
    if (name.platform == unicode || (name.platform == windows && (name.encoding <= 1 || name.encoding == 10)))
        return decode_utf16(data);
    if (name.platform != macintosh || name.encoding != 0)
        return std::nullopt;
    std::string out;
    for (const auto byte : data.data)
        detail::append_utf8(out, mac_character(byte, name.language));
    return out;
}

// Whether a stored tag is in the language asked for, regions aside.
bool in_language(std::string_view tag, std::string_view asked) {
    const auto primary = [](std::string_view t) { return t.substr(0, t.find('-')); };
    return tag == asked || primary(tag) == primary(asked);
}

} // namespace

FontNames::FontNames(const FontFace &face) {
    const auto table = face.table("name");
    if (!table)
        return;
    const Bytes name{*table};
    const std::size_t count = name.u16(2);
    const auto strings = name.tail(std::min<std::size_t>(name.u16(4), name.size()));
    name.require(6, count * 12);
    // Format 1 lists language tags for the codes from 0x8000 on.
    std::vector<std::string> tags;
    if (name.u16(0) == 1) {
        const auto at = 6 + count * 12;
        const std::size_t tag_count = name.u16(at);
        for (std::size_t i = 0; i < tag_count; ++i) {
            const std::size_t length = name.u16(at + 2 + i * 4), offset = name.u16(at + 4 + i * 4);
            tags.push_back(offset + length <= strings.size()
                               ? decode_utf16(strings.slice(offset, length)).value_or("")
                               : "");
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = 6 + i * 12;
        FontName record{name.u16(at), name.u16(at + 2), name.u16(at + 4), name.u16(at + 6), {}, {}};
        const std::size_t length = name.u16(at + 8), offset = name.u16(at + 10);
        if (offset + length > strings.size())
            continue;
        auto text = decode(strings.slice(offset, length), record);
        if (!text)
            continue;
        if (record.language >= 0x8000)
            record.language_tag = record.language - 0x8000 < tags.size() ? tags[record.language - 0x8000] : "";
        else if (record.platform == windows)
            record.language_tag = language_tag(windows_languages, record.language & 0x3FF);
        else if (record.platform == macintosh)
            record.language_tag = language_tag(mac_languages, record.language);
        record.text = std::move(*text);
        records_.push_back(std::move(record));
    }
}

std::optional<std::string> FontNames::find(unsigned name_id, std::string_view language) const {
    const FontName *best = nullptr;
    int best_rank = -1;
    for (const auto &record : records_) {
        if (record.name_id != name_id)
            continue;
        // Windows strings are the ones that current tools maintain.
        const int rank = (record.language_tag == language ? 8 : in_language(record.language_tag, language) ? 6
                          : in_language(record.language_tag, "en")                                        ? 4
                          : record.language_tag.empty()                                                   ? 2
                                                                                                          : 0) +
                         (record.platform == windows);
        if (rank > best_rank) {
            best = &record;
            best_rank = rank;
        }
    }
    return best ? std::optional(best->text) : std::nullopt;
}

} // namespace glyphometry
