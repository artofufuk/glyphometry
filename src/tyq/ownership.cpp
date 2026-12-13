#include <glyphometry/ownership.hpp>
#include <glyphometry/font.hpp>
#include "crypto.hpp"
#include "sha256.hpp"
#include <boost/locale/utf.hpp>
#include <openssl/rand.h>
#include <algorithm>
#include <bit>
#include <stdexcept>
#include <utility>

namespace glyphometry::ownership {
namespace {
using tyq::Bytes;
using tyq::PublicKey;
constexpr std::array<std::uint8_t, 8> prefix{'G','M','O','W',0,1,0,0};
constexpr std::size_t signed_size = record_size - 64;
constexpr std::uint32_t tag = 0x474d4f57, sum_target = 0xb1b0afba;

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::invalid_argument(reason);
}

void validate_name(std::string_view name) {
    require(!name.empty() && name.size() <= 119 && name.front() != ' ' && name.back() != ' ',
            "Expected a public owner name of 1 to 119 UTF-8 bytes");
    auto it = name.begin();
    while (it != name.end()) {
        const auto c = boost::locale::utf::utf_traits<char>::decode(it, name.end());
        require(c >= 32 && c <= 0x10ffff && !(c >= 127 && c <= 160) && c != 0xad &&
                c != 0x61c && !(c >= 0x2000 && c <= 0x200f) && !(c >= 0x2028 && c <= 0x202f) &&
                !(c >= 0x205f && c <= 0x206f) && c != 0x3000 && c != 0xfeff,
                "Invalid owner name or display control");
    }
}

std::uint32_t word(View b, std::size_t i) {
    return (std::uint32_t(b[i]) << 24) | (std::uint32_t(b[i+1]) << 16) |
           (std::uint32_t(b[i+2]) << 8) | b[i+3];
}

void put(Bytes &b, std::size_t i, std::uint32_t v) {
    for (int k = 3; k >= 0; --k) {
        b[i+k] = static_cast<std::uint8_t>(v);
        v >>= 8;
    }
}

std::uint32_t checksum(View b) {
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < b.size(); i += 4)
        sum += word(b, i);
    return sum;
}

void validate_font(View b) {
    require(b.size() >= 12 && b.size() <= tyq::max_font_bytes, "Invalid font length");
    const bool ttf = word(b, 0) == 0x10000;
    require(ttf || word(b, 0) == 0x4f54544f, "Expected standalone TTF or OTF");
    const auto face = FontFace::borrow(b);
    require(face.glyph_count() && face.units_per_em() && !face.table("GMOW") &&
            (ttf ? face.table("glyf") && face.table("loca") : face.table("CFF ") || face.table("CFF2")),
            "Expected one outline font without a prior GMOW claim");
    (void)face.coverage();
}

// Only the sfnt search fields, table offsets and head adjustment are
// reconstructed. Require a unique original encoding of all these fields.
std::pair<unsigned, unsigned> search_fields(unsigned n) {
    const auto p = std::bit_floor(n);
    return {(n << 16) | (16 * p), ((std::bit_width(p) - 1) << 16) | (16 * (n - p))};
}

struct Layout {
    unsigned count;
    std::size_t row, head;
};

Layout layout(View b, bool embedded) {
    require(b.size() >= 12 + (embedded ? record_size : 0) && b.size() <= tyq::max_font_bytes && b.size() % 4 == 0,
            "Embedding needs an aligned sfnt. Use a detached record.");
    const auto n = word(b, 4) >> 16;
    const auto end = 12 + 16 * n;
    require(n && n <= 4095 && end <= b.size(), "Invalid sfnt directory");
    const auto [a, c] = search_fields(n);
    require(word(b, 4) == a && word(b, 8) == c && checksum(b) == sum_target,
            "Noncanonical sfnt header or checksum. Use a detached record.");
    Layout result{n, end, 0};
    std::vector<std::pair<unsigned, unsigned>> ranges;
    bool found = false;
    for (unsigned i = 12; i < end; i += 16) {
        const auto t = word(b, i), off = word(b, i+8), len = word(b, i+12);
        require((i == 12 || t > word(b, i-16)) && off >= end && !(off % 4) &&
                off <= b.size() && len <= b.size() - off, "Invalid table order or range");
        if (len)
            ranges.emplace_back(off, off + ((len + 3u) & ~3u));
        if (t >= tag && result.row == end)
            result.row = i;
        if (t == tag) {
            require(embedded && len == record_size && off + len == b.size(), "Invalid GMOW placement");
            found = true;
        } else {
            require(!embedded || off + len <= b.size() - record_size, "Table crosses GMOW");
        }
        if (t == 0x68656164 && len >= 54)
            result.head = off;
        if (t == 0x44534947)
            require(len == 8 && word(b, off) == 1 && word(b, off+4) == 0,
                    "Keep the existing DSIG intact. Use a detached record.");
    }
    std::sort(ranges.begin(), ranges.end());
    for (std::size_t i = 1; i < ranges.size(); ++i)
        require(ranges[i-1].second <= ranges[i].first, "Overlapping sfnt tables");
    require(result.head && found == embedded, "Missing head or unexpected GMOW state");
    // Reject overlap first so total checksum work stays linear in input bytes.
    for (unsigned i = 12; i < end; i += 16) {
        const auto off = word(b, i+8), len = word(b, i+12);
        const auto table = b.subspan(off, (len + 3u) & ~3u);
        auto sum = checksum(table);
        if (word(b, i) == 0x68656164)
            sum -= word(table, 8);
        require(sum == word(b, i+4) &&
                std::all_of(table.begin()+len, table.end(), [](auto v) { return v == 0; }),
                "Invalid table checksum or padding. Use a detached record for unchanged bytes.");
    }
    return result;
}

void finish(Bytes &b, unsigned n, std::size_t head) {
    const auto [a, c] = search_fields(n);
    put(b, 4, a);
    put(b, 8, c);
    put(b, head+8, 0);
    put(b, head+8, sum_target - checksum(b));
}

Bytes message(View record, std::string_view digest) {
    Bytes data(record.begin(), record.begin() + signed_size);
    data.insert(data.end(), digest.begin(), digest.end());
    return data;
}
} // namespace

Bytes issue(View font, std::string_view name, const PublicKey &key, const tyq::Signer &sign) {
    validate_name(name);
    validate_font(font);
    Bytes record(record_size);
    std::copy(prefix.begin(), prefix.end(), record.begin());
    std::copy(key.begin(), key.end(), record.begin()+8);
    if (RAND_bytes(record.data()+40, 16) != 1)
        throw std::runtime_error("Cannot generate a copy identifier");
    record[56] = static_cast<std::uint8_t>(name.size());
    std::copy(name.begin(), name.end(), record.begin()+57);
    const auto data = message(record, detail::sha256(font));
    const auto signature = sign(data);
    require(tyq::verify(key, data, signature), "Signer does not match publisher");
    std::copy(signature.begin(), signature.end(), record.begin()+signed_size);
    return record;
}

Claim verify(View font, View record, const PublicKey &key) {
    require(font.size() <= tyq::max_font_bytes && record.size() == record_size &&
            std::equal(prefix.begin(), prefix.end(), record.begin()) &&
            std::equal(key.begin(), key.end(), record.begin()+8), "Invalid GMOW record or publisher");
    tyq::Signature signature{};
    std::copy_n(record.begin()+signed_size, signature.size(), signature.begin());
    auto digest = detail::sha256(font);
    require(tyq::verify(key, message(record, digest), signature), "Invalid GMOW signature or source");
    const auto size = record[56];
    require(size <= 119 && std::all_of(record.begin()+57+size, record.begin()+signed_size,
            [](auto b) { return b == 0; }), "Invalid GMOW name field");
    std::string name(reinterpret_cast<const char *>(record.data()+57), size);
    validate_name(name);
    validate_font(font);
    constexpr std::string_view hex = "0123456789abcdef";
    std::string id;
    for (auto b : record.subspan(40, 16)) {
        id += hex[b >> 4];
        id += hex[b & 15];
    }
    return {std::move(name), std::move(id), std::move(digest)};
}

Bytes embed(View font, View record, const PublicKey &key) {
    (void)verify(font, record, key);
    const auto [n, row, head] = layout(font, false);
    require(n < 4095 && font.size() + record_size + 16 <= tyq::max_font_bytes, "No space for GMOW");
    Bytes out;
    out.reserve(font.size() + 16 + record_size);
    out.insert(out.end(), font.begin(), font.end());
    for (unsigned i = 12; i < 12 + 16 * n; i += 16)
        put(out, i+8, word(out, i+8) + 16);
    out.insert(out.begin()+row, 16, 0);
    put(out, row, tag);
    put(out, row+4, checksum(record));
    put(out, row+8, static_cast<unsigned>(out.size()));
    put(out, row+12, record_size);
    out.insert(out.end(), record.begin(), record.end());
    finish(out, n+1, head+16);
    return out;
}

Claim verify_embedded(View font, const PublicKey &key) {
    const auto [n, row, head] = layout(font, true);
    Bytes original(font.begin(), font.end()-record_size);
    original.erase(original.begin()+row, original.begin()+row+16);
    for (unsigned i = 12; i < 12 + 16 * (n-1); i += 16)
        put(original, i+8, word(original, i+8) - 16);
    finish(original, n-1, head-16);
    return verify(original, font.last(record_size), key);
}
} // namespace glyphometry::ownership
