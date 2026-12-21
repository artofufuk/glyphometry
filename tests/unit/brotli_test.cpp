// Brotli: the static dictionary, streams from the reference encoder, streams
// built here bit by bit, and damaged streams that must be rejected cleanly.
#include "brotli.hpp"
#include "brotli_vectors.inc"
#include "../../src/support/sha256.hpp"

#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace brotli = glyphometry::brotli;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const std::string &why) {
    if (!ok) throw std::runtime_error(why);
}

template <class F> void rejects(F run, const std::string &why) {
    try {
        run();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("expected rejection: " + why);
}

Bytes decode(std::span<const std::uint8_t> in, std::size_t limit = std::size_t{1} << 24) {
    return brotli::decode(in, limit);
}

Bytes bytes(const std::string &s) { return Bytes(s.begin(), s.end()); }

// The generators that made the vectors' input.
Bytes lcg_text(std::size_t n) {
    static const char *words[] = {"the", "glyph", "font", "kerning", "outline", "The", "\xc3\x9c" "ber", "\xc3\xa7i\xc3\xa7" "ek",
                                  "width", "<html>", "http://", "  ", "\n", "contour", "x-height"};
    std::uint32_t s = 12345;
    std::string out;
    std::size_t length = 0;
    bool first = true;
    while (length < n) {
        s = (s * 1103515245u + 12345u) & 0x7fffffffu;
        const std::string word = words[(s >> 16) % 15];
        if (!first) out += ' ';
        out += word;
        length += word.size() + 1;
        first = false;
    }
    out.resize(std::min(out.size(), n));
    return bytes(out);
}

Bytes records(std::size_t n) {
    std::uint32_t s = 7;
    Bytes out;
    for (std::size_t i = 0; i < n; ++i) {
        s = (s * 1103515245u + 12345u) & 0x7fffffffu;
        out.push_back(static_cast<std::uint8_t>((i % 8) * 17 + (i % 8 == 5 ? (s >> 16) & 3 : 0)));
    }
    return out;
}

// Writes bits from the least significant end, as Brotli reads them.
struct BitWriter {
    Bytes out;
    unsigned used = 0;
    void put(std::uint32_t v, unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            if (used % 8 == 0) out.push_back(0);
            if ((v >> i) & 1) out.back() |= static_cast<std::uint8_t>(1u << (used % 8));
            ++used;
        }
    }
    void align() { used = (used + 7) / 8 * 8; }
};

// A meta-block header for `n` bytes with four length nibbles.
void meta_block(BitWriter &w, std::uint32_t n, bool last) {
    w.put(last, 1);
    if (last) w.put(0, 1); // ISLASTEMPTY
    w.put(0, 2);           // four nibbles
    w.put(n - 1, 16);
}

void reference_streams() {
    check(decode(brotli_vectors::empty).empty(), "empty stream");
    check(decode(brotli_vectors::text_q11) == lcg_text(24000), "quality 11 text");
    check(decode(brotli_vectors::text_q5) == lcg_text(24000), "quality 5 text with a 1 KiB window");
    check(decode(brotli_vectors::binary_q9) == records(20000), "font-mode records");
    const std::string words = "The tiny font of the world, with time and place; ";
    check(decode(brotli_vectors::words_q11) == bytes(words + words + words), "dictionary words");
}

void dictionary() {
    const auto d = brotli::dictionary();
    check(d.size() == 122784, "dictionary size");
    check(glyphometry::detail::sha256(d) == "20e42eb1b511c21806d4d227d07e5dd06877d8ce7b3a817f378f313653f35c70",
          "dictionary bytes");
    // The first four-letter words of RFC 7932 Appendix A.
    check(std::string(d.begin(), d.begin() + 12) == "timedownlife", "dictionary start");
}

void built_streams() {
    {
        // Two uncompressed meta-blocks and an empty last one, WBITS 16.
        BitWriter w;
        w.put(0, 1);
        meta_block(w, 3, false);
        w.put(1, 1); // ISUNCOMPRESSED
        w.align();
        for (char c : std::string("abc")) w.put(static_cast<std::uint8_t>(c), 8);
        meta_block(w, 2, false);
        w.put(1, 1);
        w.align();
        w.put('d', 8);
        w.put('e', 8);
        w.put(1, 1); // ISLAST
        w.put(1, 1); // ISLASTEMPTY
        check(decode(w.out) == bytes("abcde"), "uncompressed meta-blocks");
        rejects([&] { (void)decode(w.out, 4); }, "output over the limit");
        auto trailing = w.out;
        trailing.push_back(0);
        rejects([&] { (void)decode(trailing); }, "a byte after the stream");
        auto padding = w.out;
        padding.back() |= 0x80;
        rejects([&] { (void)decode(padding); }, "non-zero padding after the last meta-block");
    }
    {
        // One compressed meta-block: simple prefix codes with one symbol
        // each, so every command inserts "a" then copies distance 1.
        BitWriter w;
        w.put(0, 1);
        meta_block(w, 9, true);
        for (int i = 0; i < 3; ++i) w.put(0, 1); // one block type each
        w.put(0, 2);                             // NPOSTFIX
        w.put(0, 4);                             // NDIRECT
        w.put(0, 2);                             // LSB6
        w.put(0, 1);                             // one literal tree
        w.put(0, 1);                             // one distance tree
        w.put(1, 2);                             // literals: simple, one symbol
        w.put(0, 2);
        w.put('a', 8);
        // Insert 1, copy 8 is command 142: cell 2 (insert and copy codes
        // 0 to 7, explicit distance), insert code 1, copy code 6.
        w.put(1, 2);
        w.put(0, 2);
        w.put(142, 10);
        w.put(1, 2); // distance: simple, one symbol, code 16 (distance 1)
        w.put(0, 2);
        w.put(16, 6);
        w.put(0, 1); // extra bits of distance code 16
        check(decode(w.out) == bytes("aaaaaaaaa"), "simple prefix codes");
    }
}

void damaged_streams() {
    const std::span<const std::uint8_t> good = brotli_vectors::text_q11;
    for (std::size_t n = 0; n < good.size(); ++n) {
        rejects([&] { (void)decode(good.first(n)); }, "truncated at " + std::to_string(n));
    }
    rejects([&] { (void)decode(brotli_vectors::text_q11, 1000); }, "output larger than allowed");
    // A large-window stream header.
    const std::uint8_t large_window[] = {0x11, 0x01, 0x8c, 0x0c};
    rejects([&] { (void)decode(large_window); }, "large window");

    // Flipped bits either decode or are rejected; they never read or write
    // out of bounds (run under the sanitizers).
    std::uint32_t s = 99;
    int rejected = 0;
    for (int round = 0; round < 3000; ++round) {
        Bytes damaged(good.begin(), good.end());
        for (int k = 0; k < 1 + round % 4; ++k) {
            s = s * 1664525u + 1013904223u;
            damaged[(s >> 8) % damaged.size()] ^= static_cast<std::uint8_t>(1u << (s >> 29));
        }
        try {
            (void)decode(damaged, 1 << 20);
        } catch (const std::runtime_error &) {
            ++rejected;
        }
    }
    check(rejected > 2500, "damaged streams are mostly rejected");
}
} // namespace

int main() {
    try {
        dictionary();
        reference_streams();
        built_streams();
        damaged_streams();
    } catch (const std::exception &e) {
        std::cerr << "brotli_test: " << e.what() << '\n';
        return 1;
    }
    std::cout << "brotli_test: ok\n";
    return 0;
}
