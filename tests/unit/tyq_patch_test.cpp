#include "patch.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using glyphometry::tyq::PairTemplate;

auto replace_pairs(PairTemplate::View sfnt, PairTemplate::View expected, PairTemplate::View replacement) {
    const PairTemplate layout({sfnt.begin(), sfnt.end()});
    layout.expect_pairs(expected);
    return layout.replace(replacement);
}

constexpr std::uint32_t kSfntVersion = 0x00010000u;
constexpr std::uint32_t kHeadMagic = 0x5F0F3CF5u;
constexpr std::uint32_t kCheckSumMagic = 0xB1B0AFBAu;
constexpr std::size_t kMaxSfntSize = 16u * 1024u * 1024u;

constexpr std::array<std::string_view, 11> kCanonTags = {
    "GPOS", "OS/2", "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp", "name", "post",
};

int g_failures = 0;

void check_impl(bool cond, const char *expr, int line) {
    if (!cond) {
        std::cerr << "FAIL line " << line << ": " << expr << '\n';
        ++g_failures;
    }
}

template <class Fn>
bool does_throw(Fn &&fn) {
    try {
        fn();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

#define CHECK(expr) check_impl((expr), #expr, __LINE__)
#define CHECK_THROWS(expr) CHECK(does_throw([&] { (void)(expr); }))

std::uint16_t read_u16(std::span<const std::uint8_t> b, std::size_t off) {
    return static_cast<std::uint16_t>(
        (static_cast<unsigned>(b[off]) << 8u) | static_cast<unsigned>(b[off + 1u]));
}

std::uint32_t read_u32(std::span<const std::uint8_t> b, std::size_t off) {
    return (static_cast<std::uint32_t>(b[off]) << 24u) |
           (static_cast<std::uint32_t>(b[off + 1u]) << 16u) |
           (static_cast<std::uint32_t>(b[off + 2u]) << 8u) |
           static_cast<std::uint32_t>(b[off + 3u]);
}

void write_u16(std::vector<std::uint8_t> &b, std::size_t off, std::uint16_t v) {
    b[off] = static_cast<std::uint8_t>((v >> 8u) & 0xFFu);
    b[off + 1u] = static_cast<std::uint8_t>(v & 0xFFu);
}

void write_u32(std::vector<std::uint8_t> &b, std::size_t off, std::uint32_t v) {
    b[off] = static_cast<std::uint8_t>((v >> 24u) & 0xFFu);
    b[off + 1u] = static_cast<std::uint8_t>((v >> 16u) & 0xFFu);
    b[off + 2u] = static_cast<std::uint8_t>((v >> 8u) & 0xFFu);
    b[off + 3u] = static_cast<std::uint8_t>(v & 0xFFu);
}

void push_u16(std::vector<std::uint8_t> &b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    b.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void push_u32(std::vector<std::uint8_t> &b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
    b.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    b.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    b.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

std::uint32_t checksum(std::span<const std::uint8_t> data) {
    std::uint32_t sum = 0u;
    const std::size_t full = data.size() & ~std::size_t{3u};
    for (std::size_t i = 0u; i < full; i += 4u)
        sum += read_u32(data, i);
    if (full < data.size()) {
        std::uint32_t tail = 0u;
        for (std::size_t j = 0u; full + j < data.size(); ++j)
            tail |= static_cast<std::uint32_t>(data[full + j]) << static_cast<unsigned>(24u - 8u * j);
        sum += tail;
    }
    return sum;
}

void recompute_global_adj(std::vector<std::uint8_t> &sfnt, std::size_t head_off) {
    write_u32(sfnt, head_off + 8u, 0u);
    write_u32(sfnt, head_off + 8u, kCheckSumMagic - checksum(std::span<const std::uint8_t>{sfnt}));
}

std::vector<std::uint8_t> make_bytes(std::size_t n, std::uint8_t seed) {
    std::vector<std::uint8_t> out(n);
    for (std::size_t i = 0u; i < n; ++i)
        out[i] = static_cast<std::uint8_t>((static_cast<unsigned>(seed) + i * 37u) & 0xFFu);
    return out;
}

std::vector<std::uint8_t> make_head(std::size_t len = 54u, std::uint32_t magic = kHeadMagic) {
    auto h = make_bytes(len, 0xA1u);
    if (len >= 12u)
        write_u32(h, 8u, 0u);
    if (len >= 16u)
        write_u32(h, 12u, magic);
    return h;
}

struct Table {
    std::string tag;
    std::vector<std::uint8_t> data;
};

struct Built {
    std::vector<std::uint8_t> bytes;
    std::size_t gpos_off{};
    std::size_t gpos_len{};
    std::size_t head_off{};
    bool has_head{};
};

std::vector<Table> canonical_tables(std::vector<std::uint8_t> gpos) {
    return {
        {"GPOS", std::move(gpos)},
        {"OS/2", make_bytes(7u, 0x11u)},
        {"cmap", make_bytes(3u, 0x22u)},
        {"glyf", make_bytes(5u, 0x33u)},
        {"head", make_head(54u, kHeadMagic)},
        {"hhea", make_bytes(1u, 0x44u)},
        {"hmtx", make_bytes(6u, 0x55u)},
        {"loca", make_bytes(2u, 0x66u)},
        {"maxp", make_bytes(9u, 0x77u)},
        {"name", make_bytes(11u, 0x88u)},
        {"post", make_bytes(15u, 0x99u)},
    };
}

Built build_sfnt(const std::vector<Table> &tables,
                 std::size_t pre_gap = 0u,
                 std::size_t gap_after_idx = ~std::size_t{0},
                 bool pad_tables = true) {
    Built res;
    const auto n = static_cast<std::uint32_t>(tables.size());
    const auto entry_sel = n > 0u ? static_cast<std::uint16_t>(std::bit_width(n) - 1) : std::uint16_t{0};
    const auto search_range = n > 0u ? static_cast<std::uint16_t>((1u << static_cast<unsigned>(entry_sel)) * 16u)
                                     : std::uint16_t{0};
    const auto range_shift = static_cast<std::uint16_t>(n * 16u - search_range);

    push_u32(res.bytes, kSfntVersion);
    push_u16(res.bytes, static_cast<std::uint16_t>(n));
    push_u16(res.bytes, search_range);
    push_u16(res.bytes, entry_sel);
    push_u16(res.bytes, range_shift);

    std::size_t off = 12u + 16u * tables.size() + pre_gap;
    for (std::size_t i = 0u; i < tables.size(); ++i) {
        std::vector<std::uint8_t> d = tables[i].data;
        if (tables[i].tag == "head") {
            res.head_off = off;
            res.has_head = (d.size() >= 12u);
            if (d.size() >= 12u)
                write_u32(d, 8u, 0u);
        }
        if (tables[i].tag == "GPOS") {
            res.gpos_off = off;
            res.gpos_len = d.size();
        }
        for (char c : tables[i].tag)
            res.bytes.push_back(static_cast<std::uint8_t>(c));
        push_u32(res.bytes, checksum(std::span<const std::uint8_t>{d}));
        push_u32(res.bytes, static_cast<std::uint32_t>(off));
        push_u32(res.bytes, static_cast<std::uint32_t>(d.size()));

        const std::size_t pad = pad_tables ? ((4u - (d.size() & 3u)) & 3u) : 0u;
        off += d.size() + pad;
        if (i == gap_after_idx)
            off += 4u;
    }

    res.bytes.insert(res.bytes.end(), pre_gap, std::uint8_t{0});
    for (std::size_t i = 0u; i < tables.size(); ++i) {
        std::vector<std::uint8_t> d = tables[i].data;
        if (tables[i].tag == "head" && d.size() >= 12u)
            write_u32(d, 8u, 0u);
        res.bytes.insert(res.bytes.end(), d.begin(), d.end());
        if (pad_tables) {
            const std::size_t pad = (4u - (d.size() & 3u)) & 3u;
            res.bytes.insert(res.bytes.end(), pad, std::uint8_t{0});
        }
        if (i == gap_after_idx)
            res.bytes.insert(res.bytes.end(), 4u, std::uint8_t{0});
    }

    if (res.has_head)
        recompute_global_adj(res.bytes, res.head_off);
    return res;
}

void verify_patched(std::span<const std::uint8_t> orig,
                    std::span<const std::uint8_t> patched,
                    const Built &meta,
                    std::span<const std::uint8_t> expected,
                    std::span<const std::uint8_t> replacement) {
    CHECK(patched.size() == orig.size());
    CHECK(read_u32(patched, 0u) == kSfntVersion);
    CHECK(read_u16(patched, 4u) == std::uint16_t{11});
    CHECK(read_u16(patched, 6u) == std::uint16_t{128});
    CHECK(read_u16(patched, 8u) == std::uint16_t{3});
    CHECK(read_u16(patched, 10u) == std::uint16_t{48});

    const std::uint32_t old_gpos_cs = checksum(expected);
    const std::uint32_t new_gpos_cs = checksum(replacement);
    const std::uint32_t old_adj = read_u32(orig, meta.head_off + 8u);
    const std::uint32_t new_adj = read_u32(patched, meta.head_off + 8u);

    CHECK(read_u32(patched, 16u) == new_gpos_cs);
    CHECK(new_adj == static_cast<std::uint32_t>(old_adj - 2u * (new_gpos_cs - old_gpos_cs)));
    CHECK(checksum(patched) == kCheckSumMagic);

    const auto head_slice = patched.subspan(meta.head_off, 54u);
    CHECK(static_cast<std::uint32_t>(checksum(head_slice) - new_adj) == read_u32(patched, 12u + 4u * 16u + 4u));

    const auto got_gpos = patched.subspan(meta.gpos_off, meta.gpos_len);
    CHECK(std::equal(got_gpos.begin(), got_gpos.end(), replacement.begin(), replacement.end()));

    bool untouched_ok = true;
    for (std::size_t i = 0u; i < orig.size(); ++i) {
        const bool in_gpos = (i >= meta.gpos_off && i < meta.gpos_off + meta.gpos_len);
        const bool in_gpos_cs = (i >= 16u && i < 20u);
        const bool in_head_adj = (i >= meta.head_off + 8u && i < meta.head_off + 12u);
        if (!in_gpos && !in_gpos_cs && !in_head_adj && patched[i] != orig[i]) {
            untouched_ok = false;
            break;
        }
    }
    CHECK(untouched_ok);
}

void test_happy_and_odd_lengths() {
    for (std::size_t len : {std::size_t{1}, std::size_t{2}, std::size_t{3},
                            std::size_t{4}, std::size_t{5}, std::size_t{13}, std::size_t{32}}) {
        const auto orig_gpos = make_bytes(len, 0x10u);
        const auto repl_gpos = make_bytes(len, 0x7Eu);
        const auto repl2_gpos = make_bytes(len, 0xC3u);
        const auto f = build_sfnt(canonical_tables(orig_gpos));

        const auto out1 = replace_pairs(f.bytes, orig_gpos, repl_gpos);
        const auto out2 = replace_pairs(f.bytes, orig_gpos, repl_gpos);
        CHECK(out1 == out2);
        verify_patched(f.bytes, out1, f, orig_gpos, repl_gpos);

        // Chain patch and round-trip revert.
        const auto chained = replace_pairs(out1, repl_gpos, repl2_gpos);
        verify_patched(out1, chained, f, repl_gpos, repl2_gpos);
        const auto reverted = replace_pairs(out1, repl_gpos, orig_gpos);
        CHECK(reverted == f.bytes);

        // No-op patch returns identical copy.
        const auto noop = replace_pairs(f.bytes, orig_gpos, orig_gpos);
        CHECK(noop == f.bytes);
    }

    // Aliasing expected/replacement views pointing into sfnt buffer.
    const auto gpos = make_bytes(7u, 0x25u);
    const auto f = build_sfnt(canonical_tables(gpos));
    const auto sfnt_span = std::span<const std::uint8_t>{f.bytes};
    const auto exp_view = sfnt_span.subspan(f.gpos_off, f.gpos_len);
    const auto repl_view = sfnt_span.subspan(f.head_off, f.gpos_len);
    const auto patched = replace_pairs(sfnt_span, exp_view, repl_view);
    verify_patched(f.bytes, patched, f, exp_view, repl_view);
}

void test_single_bit_changes_and_tamper() {
    const auto orig_gpos = make_bytes(5u, 0x3Au);
    const auto f = build_sfnt(canonical_tables(orig_gpos));

    // Single-bit patch at every byte position of an odd-length GPOS.
    for (std::size_t pos = 0u; pos < orig_gpos.size(); ++pos) {
        auto repl = orig_gpos;
        repl[pos] ^= std::uint8_t{0x01};
        const auto out = replace_pairs(f.bytes, orig_gpos, repl);
        verify_patched(f.bytes, out, f, orig_gpos, repl);
        CHECK(replace_pairs(out, repl, orig_gpos) == f.bytes);
    }

    // Exhaustive single-bit tamper across every byte of the SFNT.
    const auto repl_gpos = make_bytes(5u, 0x91u);
    for (std::size_t pos = 0u; pos < f.bytes.size(); ++pos) {
        for (std::uint8_t mask : {std::uint8_t{0x01}, std::uint8_t{0x10}, std::uint8_t{0x80}}) {
            auto tampered = f.bytes;
            tampered[pos] ^= mask;
            CHECK_THROWS(replace_pairs(tampered, orig_gpos, repl_gpos));
        }
    }
}

void test_header_and_search_params() {
    const auto gpos = make_bytes(5u, 0x12u);
    const auto repl = make_bytes(5u, 0x34u);
    const auto base = build_sfnt(canonical_tables(gpos));

    auto mutate_u32 = [&](std::size_t off, std::uint32_t v) {
        auto b = base.bytes;
        write_u32(b, off, v);
        recompute_global_adj(b, base.head_off);
        CHECK(checksum(std::span<const std::uint8_t>{b}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    };
    auto mutate_u16 = [&](std::size_t off, std::uint16_t v) {
        auto b = base.bytes;
        write_u16(b, off, v);
        recompute_global_adj(b, base.head_off);
        CHECK(checksum(std::span<const std::uint8_t>{b}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    };

    mutate_u32(0u, 0x4F54544Fu); // OTTO
    mutate_u32(0u, 0x00010001u);
    mutate_u32(0u, 0u);
    mutate_u16(4u, 10u);
    mutate_u16(4u, 12u);
    mutate_u16(6u, 127u);
    mutate_u16(6u, 129u);
    mutate_u16(6u, 64u);
    mutate_u16(8u, 2u);
    mutate_u16(8u, 4u);
    mutate_u16(10u, 47u);
    mutate_u16(10u, 49u);
    mutate_u16(10u, 0u);
}

void test_tags_ordering_duplicates_missing() {
    const auto gpos = make_bytes(5u, 0x12u);
    const auto repl = make_bytes(5u, 0x34u);

    // Unknown tag replacing post.
    {
        auto t = canonical_tables(gpos);
        t[10].tag = "kern";
        const auto f = build_sfnt(t);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Duplicate tag (two GPOS, missing OS/2).
    {
        auto t = canonical_tables(gpos);
        t[1].tag = "GPOS";
        const auto f = build_sfnt(t);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Duplicate head replacing hhea.
    {
        auto t = canonical_tables(gpos);
        t[5].tag = "head";
        t[5].data = make_head();
        const auto f = build_sfnt(t);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Unsorted tags (swap GPOS and OS/2).
    {
        auto t = canonical_tables(gpos);
        std::swap(t[0], t[1]);
        const auto f = build_sfnt(t);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Unsorted tags (swap name and post).
    {
        auto t = canonical_tables(gpos);
        std::swap(t[9], t[10]);
        const auto f = build_sfnt(t);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Missing GPOS (10 tables).
    {
        auto t = canonical_tables(gpos);
        t.erase(t.begin());
        const auto f = build_sfnt(t);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Extra 12th table (kern).
    {
        auto t = canonical_tables(gpos);
        t.push_back({"kern", make_bytes(4u, 0xEEu)});
        std::sort(t.begin(), t.end(), [](const Table &a, const Table &b) { return a.tag < b.tag; });
        const auto f = build_sfnt(t);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
}

void test_offsets_padding_bounds_trailing() {
    const auto gpos = make_bytes(5u, 0x12u);
    const auto repl = make_bytes(5u, 0x34u);
    const auto base = build_sfnt(canonical_tables(gpos));

    // Gap before first table.
    {
        const auto f = build_sfnt(canonical_tables(gpos), 4u);
        CHECK(checksum(std::span<const std::uint8_t>{f.bytes}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Gap between GPOS and OS/2.
    {
        const auto f = build_sfnt(canonical_tables(gpos), 0u, 0u);
        CHECK(checksum(std::span<const std::uint8_t>{f.bytes}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Unaligned table offsets (no padding between odd tables).
    {
        const auto f = build_sfnt(canonical_tables(gpos), 0u, ~std::size_t{0}, false);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Out-of-order table data (directory sorted, but GPOS and OS/2 data swapped).
    {
        auto t = canonical_tables(make_bytes(8u, 0x12u));
        t[1].data = make_bytes(8u, 0x55u);
        auto f = build_sfnt(t);
        const std::uint32_t gpos_off = read_u32(f.bytes, 12u + 8u);
        const std::uint32_t os2_off = read_u32(f.bytes, 12u + 16u + 8u);
        write_u32(f.bytes, 12u + 8u, os2_off);
        write_u32(f.bytes, 12u + 16u + 8u, gpos_off);
        std::swap_ranges(f.bytes.begin() + static_cast<std::ptrdiff_t>(gpos_off),
                         f.bytes.begin() + static_cast<std::ptrdiff_t>(gpos_off + 8u),
                         f.bytes.begin() + static_cast<std::ptrdiff_t>(os2_off));
        recompute_global_adj(f.bytes, f.head_off);
        CHECK(checksum(std::span<const std::uint8_t>{f.bytes}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(f.bytes, t[0].data, make_bytes(8u, 0x77u)));
    }
    // Overlapping offsets.
    {
        auto b = base.bytes;
        write_u32(b, 12u + 16u + 8u, static_cast<std::uint32_t>(base.gpos_off));
        recompute_global_adj(b, base.head_off);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    }
    // Overflowing offset / length values.
    for (std::uint32_t bad_len : {0xFFFFFFFFu, 0xFFFFFFFDu, 0x80000000u}) {
        auto b = base.bytes;
        write_u32(b, 12u + 12u, bad_len);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    }
    {
        auto b = base.bytes;
        write_u32(b, 12u + 8u, 0xFFFFFFFCu);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    }
    // Nonzero padding bytes (after GPOS, after head, after post) with valid global checksum.
    for (std::size_t pad_pos : {base.gpos_off + 5u, base.gpos_off + 7u,
                                base.head_off + 54u, base.head_off + 55u,
                                base.bytes.size() - 1u}) {
        auto b = base.bytes;
        b[pad_pos] = 0x01u;
        recompute_global_adj(b, base.head_off);
        CHECK(checksum(std::span<const std::uint8_t>{b}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    }
    // Truncations (empty, header, directory, table body, trailing padding of last table).
    for (std::size_t cut : {std::size_t{0}, std::size_t{11}, std::size_t{187},
                            base.gpos_off + 2u, base.bytes.size() - 1u, base.bytes.size() - 4u}) {
        const auto trunc = std::span<const std::uint8_t>{base.bytes}.subspan(0u, cut);
        CHECK_THROWS(replace_pairs(trunc, gpos, repl));
    }
    // Trailing bytes (1 byte and 4 zero bytes keeping global checksum valid).
    {
        auto b1 = base.bytes;
        b1.push_back(0u);
        CHECK_THROWS(replace_pairs(b1, gpos, repl));

        auto b4 = base.bytes;
        b4.insert(b4.end(), 4u, std::uint8_t{0});
        CHECK(checksum(std::span<const std::uint8_t>{b4}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(b4, gpos, repl));
    }
}

void test_checksums_and_head_checks() {
    const auto gpos = make_bytes(5u, 0x12u);
    const auto repl = make_bytes(5u, 0x34u);
    const auto base = build_sfnt(canonical_tables(gpos));

    // Corrupt directory checksum for GPOS (0), cmap (2), head (4) with global checksum rebalanced.
    for (std::size_t idx : {std::size_t{0}, std::size_t{2}, std::size_t{4}}) {
        auto b = base.bytes;
        const std::size_t cs_off = 12u + idx * 16u + 4u;
        write_u32(b, cs_off, read_u32(b, cs_off) + 1u);
        recompute_global_adj(b, base.head_off);
        CHECK(checksum(std::span<const std::uint8_t>{b}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    }

    // Corrupt head.checkSumAdjustment only (all table checksums remain valid; global sum fails).
    {
        auto b = base.bytes;
        write_u32(b, base.head_off + 8u, read_u32(b, base.head_off + 8u) + 1u);
        CHECK(checksum(std::span<const std::uint8_t>{b}) != kCheckSumMagic);
        CHECK_THROWS(replace_pairs(b, gpos, repl));
    }

    // head checksum computed WITHOUT zeroing checkSumAdjustment, while global checksum passes.
    {
        std::vector<Table> even_tables;
        for (std::string_view tag : kCanonTags) {
            if (tag == "head")
                even_tables.push_back({"head", make_head(54u, kHeadMagic)});
            else
                even_tables.push_back({std::string(tag), make_bytes(8u, 0x42u)});
        }
        auto f = build_sfnt(even_tables);
        const std::uint32_t orig_adj = read_u32(f.bytes, f.head_off + 8u);
        CHECK((orig_adj & 1u) == 0u);
        const std::uint32_t bad_adj = (orig_adj != 0u) ? (orig_adj >> 1u) : 0x80000000u;
        const std::size_t head_cs_off = 12u + 4u * 16u + 4u;
        const std::uint32_t cs_zero = read_u32(f.bytes, head_cs_off);
        write_u32(f.bytes, head_cs_off, cs_zero + bad_adj);
        write_u32(f.bytes, f.head_off + 8u, bad_adj);
        CHECK(bad_adj != 0u);
        CHECK(checksum(std::span<const std::uint8_t>{f.bytes}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(f.bytes, even_tables[0].data, make_bytes(8u, 0x99u)));
    }

    // Bad head magicNumber (with valid head checksum and global checksum).
    for (std::uint32_t bad_magic : {0x5F0F3CF4u, 0u, 0xFFFFFFFFu}) {
        auto t = canonical_tables(gpos);
        t[4].data = make_head(54u, bad_magic);
        const auto f = build_sfnt(t);
        CHECK(checksum(std::span<const std::uint8_t>{f.bytes}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }

    // Bad head length (with valid checksums).
    for (std::size_t bad_len : {std::size_t{0}, std::size_t{12}, std::size_t{16},
                                std::size_t{52}, std::size_t{53}, std::size_t{55}, std::size_t{56}}) {
        auto t = canonical_tables(gpos);
        t[4].data = make_head(bad_len, kHeadMagic);
        const auto f = build_sfnt(t);
        if (bad_len >= 12u)
            CHECK(checksum(std::span<const std::uint8_t>{f.bytes}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
}

void test_gpos_expected_replacement_and_size_limit() {
    const auto gpos = make_bytes(5u, 0x12u);
    const auto repl = make_bytes(5u, 0x34u);
    const auto base = build_sfnt(canonical_tables(gpos));
    const std::vector<std::uint8_t> empty;

    // Empty GPOS table in SFNT.
    {
        const auto f = build_sfnt(canonical_tables(empty));
        CHECK(checksum(std::span<const std::uint8_t>{f.bytes}) == kCheckSumMagic);
        CHECK_THROWS(replace_pairs(f.bytes, empty, empty));
        CHECK_THROWS(replace_pairs(f.bytes, gpos, repl));
    }
    // Empty expected / mismatched expected / different-length replacement.
    CHECK_THROWS(replace_pairs(base.bytes, empty, empty));
    CHECK_THROWS(replace_pairs(base.bytes, gpos, empty));
    CHECK_THROWS(replace_pairs(base.bytes, gpos, make_bytes(4u, 0x34u)));
    CHECK_THROWS(replace_pairs(base.bytes, gpos, make_bytes(6u, 0x34u)));
    CHECK_THROWS(replace_pairs(base.bytes, make_bytes(4u, 0x12u), make_bytes(4u, 0x34u)));
    CHECK_THROWS(replace_pairs(base.bytes, make_bytes(6u, 0x12u), make_bytes(6u, 0x34u)));
    {
        auto wrong_exp = gpos;
        wrong_exp[4] ^= std::uint8_t{0x01};
        CHECK_THROWS(replace_pairs(base.bytes, wrong_exp, repl));
    }

    // Exact 16 MiB SFNT succeeds; 16 MiB + 4 and 16 MiB + 1 fail.
    {
        std::vector<Table> t;
        for (std::string_view tag : kCanonTags) {
            if (tag == "GPOS")
                t.push_back({"GPOS", gpos}); // padded 8
            else if (tag == "head")
                t.push_back({"head", make_head(54u, kHeadMagic)}); // padded 56
            else
                t.push_back({std::string(tag), make_bytes(4u, 0x20u)});
        }
        // Header+dir = 188; non-glyf tables = 8 + 56 + 8*4 = 96; total = 284.
        t[3].data.assign(kMaxSfntSize - 284u, std::uint8_t{0x5A});
        const auto exact = build_sfnt(t);
        CHECK(exact.bytes.size() == kMaxSfntSize);
        const auto patched = replace_pairs(exact.bytes, gpos, repl);
        verify_patched(exact.bytes, patched, exact, gpos, repl);

        t[3].data.resize(kMaxSfntSize - 280u, std::uint8_t{0x5A});
        const auto over4 = build_sfnt(t);
        CHECK(over4.bytes.size() == kMaxSfntSize + 4u);
        CHECK_THROWS(replace_pairs(over4.bytes, gpos, repl));

        std::vector<std::uint8_t> over1(kMaxSfntSize + 1u, std::uint8_t{0});
        CHECK_THROWS(replace_pairs(over1, gpos, repl));
    }
}

} // namespace

int main() {
    test_happy_and_odd_lengths();
    test_single_bit_changes_and_tamper();
    test_header_and_search_params();
    test_tags_ordering_duplicates_missing();
    test_offsets_padding_bounds_trailing();
    test_checksums_and_head_checks();
    test_gpos_expected_replacement_and_size_limit();
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    return 0;
}
