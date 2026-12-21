#include "brotli.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>

// Brotli decoding as RFC 7932 specifies it: stream header (section 9.1),
// meta-block headers (9.2, 9.3), prefix codes (3), block switching (6),
// context modeling (7), distances (4), commands (5) and the static
// dictionary with its transforms (8, appendices A and B).

namespace glyphometry::brotli {
namespace {

#include "brotli_dictionary.inc"

[[noreturn]] void invalid(const char *why) { throw std::runtime_error(std::string("Invalid Brotli stream: ") + why); }

// Bits are read from the least significant end of each byte. Past the end of
// the input the reader supplies zeros for peeking, but consuming them fails.
class BitReader {
public:
    explicit BitReader(std::span<const std::uint8_t> in) : in_(in) {}

    std::uint32_t peek(unsigned n) {
        fill(n);
        return static_cast<std::uint32_t>(acc_ & ((std::uint64_t{1} << n) - 1));
    }
    void skip(unsigned n) {
        if (n > avail_) invalid("truncated");
        acc_ = n == 64 ? 0 : acc_ >> n;
        avail_ -= n;
        consumed_ += n;
    }
    std::uint32_t bits(unsigned n) {
        if (n == 0) return 0;
        const auto v = peek(n);
        skip(n);
        return v;
    }
    // Moves to the next byte boundary; the skipped bits must be zero.
    void align_zero() {
        const unsigned pad = static_cast<unsigned>((8 - consumed_ % 8) % 8);
        if (bits(pad) != 0) invalid("non-zero padding");
    }
    // Byte position of the next bit; only meaningful when aligned.
    std::size_t byte_position() const { return static_cast<std::size_t>(consumed_ / 8); }
    bool at_end() const { return byte_position() >= in_.size(); }
    void copy_bytes(std::uint8_t *out, std::size_t n) {
        const auto at = byte_position();
        if (at > in_.size() || n > in_.size() - at) invalid("truncated");
        std::memcpy(out, in_.data() + at, n);
        seek_bytes(at + n);
    }
    void skip_bytes(std::size_t n) {
        const auto at = byte_position();
        if (at > in_.size() || n > in_.size() - at) invalid("truncated");
        seek_bytes(at + n);
    }

private:
    void seek_bytes(std::size_t at) {
        next_ = at;
        acc_ = 0;
        avail_ = 0;
        consumed_ = static_cast<std::uint64_t>(at) * 8;
    }
    // Loads input until `n` (at most 32) bits are available or the input
    // ends; past the end, peeked bits are zero and skip() refuses them.
    void fill(unsigned n) {
        while (avail_ < n && next_ < in_.size()) {
            acc_ |= std::uint64_t{in_[next_++]} << avail_;
            avail_ += 8;
        }
    }

    std::span<const std::uint8_t> in_;
    std::size_t next_ = 0;
    std::uint64_t acc_ = 0;
    unsigned avail_ = 0; // bits in acc_ that came from the input
    std::uint64_t consumed_ = 0;
};

// ---------------------------------------------------------------------------
// Prefix codes

constexpr unsigned kMaxCodeLength = 15;
constexpr unsigned kRootBits = 8;

// A canonical prefix code with a lookup table: the root table is indexed by
// the next 8 bits; longer codes continue in a second-level table.
class PrefixCode {
public:
    // A code that always yields `symbol` and reads no bits.
    static PrefixCode single(std::uint16_t symbol) {
        PrefixCode c;
        c.single_ = true;
        c.symbol_ = symbol;
        return c;
    }

    // Builds the code from code lengths (0 = unused). The lengths must form
    // a complete code.
    static PrefixCode from_lengths(std::span<const std::uint8_t> lengths) {
        std::array<std::uint16_t, kMaxCodeLength + 1> count{};
        unsigned used = 0;
        std::uint16_t last = 0;
        for (std::size_t s = 0; s < lengths.size(); ++s) {
            if (lengths[s] > kMaxCodeLength) invalid("code length too long");
            if (lengths[s]) {
                ++count[lengths[s]];
                ++used;
                last = static_cast<std::uint16_t>(s);
            }
        }
        if (used == 0) invalid("empty prefix code");
        if (used == 1) return single(last);
        // Completeness: the code must use the whole code space.
        std::uint32_t space = 0;
        for (unsigned len = 1; len <= kMaxCodeLength; ++len) space += std::uint32_t{count[len]} << (kMaxCodeLength - len);
        if (space != (1u << kMaxCodeLength)) invalid("incomplete or oversubscribed prefix code");

        // Canonical codes: by length, then by symbol.
        std::array<std::uint32_t, kMaxCodeLength + 1> next{};
        std::uint32_t code = 0;
        for (unsigned len = 1; len <= kMaxCodeLength; ++len) {
            next[len] = code;
            code = (code + count[len]) << 1;
        }

        PrefixCode c;
        c.root_.assign(1u << kRootBits, Entry{});
        // Second-level table sizes, per root slot of the long codes.
        std::array<std::uint8_t, 1u << kRootBits> sub_bits{};
        std::vector<std::pair<std::uint32_t, std::uint16_t>> codes(lengths.size(), {0, 0});
        auto assigned = next;
        for (std::size_t s = 0; s < lengths.size(); ++s) {
            const unsigned len = lengths[s];
            if (!len) continue;
            const std::uint32_t reversed = reverse(assigned[len]++, len);
            codes[s] = {reversed, static_cast<std::uint16_t>(len)};
            if (len > kRootBits) {
                auto &b = sub_bits[reversed & ((1u << kRootBits) - 1)];
                b = static_cast<std::uint8_t>(std::max<unsigned>(b, len - kRootBits));
            }
        }
        std::array<std::uint16_t, 1u << kRootBits> sub_start{};
        std::size_t total = 1u << kRootBits;
        for (unsigned slot = 0; slot < (1u << kRootBits); ++slot) {
            if (!sub_bits[slot]) continue;
            sub_start[slot] = static_cast<std::uint16_t>(total);
            c.root_[slot] = Entry{static_cast<std::uint16_t>(total), 0, sub_bits[slot]};
            total += std::size_t{1} << sub_bits[slot];
        }
        c.root_.resize(total, Entry{});
        for (std::size_t s = 0; s < lengths.size(); ++s) {
            const auto [reversed, len] = codes[s];
            if (!len) continue;
            if (len <= kRootBits) {
                for (std::uint32_t i = reversed; i < (1u << kRootBits); i += 1u << len)
                    c.root_[i] = Entry{static_cast<std::uint16_t>(s), static_cast<std::uint8_t>(len), 0};
            } else {
                const unsigned slot = reversed & ((1u << kRootBits) - 1);
                const unsigned bits = sub_bits[slot];
                const unsigned rest = reversed >> kRootBits;
                const unsigned sublen = len - kRootBits;
                for (std::uint32_t i = rest; i < (1u << bits); i += 1u << sublen)
                    c.root_[sub_start[slot] + i] = Entry{static_cast<std::uint16_t>(s), static_cast<std::uint8_t>(sublen), 0};
            }
        }
        return c;
    }

    std::uint16_t read(BitReader &in) const {
        if (single_) return symbol_;
        const auto peeked = in.peek(kMaxCodeLength);
        const auto &e = root_[peeked & ((1u << kRootBits) - 1)];
        if (!e.sub) {
            in.skip(e.length);
            return e.value;
        }
        const auto &f = root_[e.value + ((peeked >> kRootBits) & ((1u << e.sub) - 1))];
        in.skip(kRootBits + f.length);
        return f.value;
    }

private:
    struct Entry {
        std::uint16_t value = 0; // symbol, or start of a second-level table
        std::uint8_t length = 0; // bits of the code (beyond the root bits in a second-level table)
        std::uint8_t sub = 0;    // second-level table bits, for a root entry that links to one
    };

    static std::uint32_t reverse(std::uint32_t v, unsigned n) {
        std::uint32_t r = 0;
        for (unsigned i = 0; i < n; ++i) r |= ((v >> i) & 1u) << (n - 1 - i);
        return r;
    }

    bool single_ = false;
    std::uint16_t symbol_ = 0;
    std::vector<Entry> root_;
};

unsigned alphabet_bits(unsigned alphabet_size) {
    unsigned bits = 0;
    while ((1u << bits) < alphabet_size) ++bits;
    return bits;
}

// Section 3.4: one to four symbols with fixed code lengths.
PrefixCode read_simple_code(BitReader &in, unsigned alphabet_size) {
    const unsigned nsym = in.bits(2) + 1;
    const unsigned bits = alphabet_bits(alphabet_size);
    std::array<std::uint16_t, 4> sym{};
    for (unsigned i = 0; i < nsym; ++i) {
        sym[i] = static_cast<std::uint16_t>(in.bits(bits));
        if (sym[i] >= alphabet_size) invalid("symbol outside the alphabet");
        for (unsigned j = 0; j < i; ++j)
            if (sym[j] == sym[i]) invalid("repeated symbol in a simple prefix code");
    }
    if (nsym == 1) return PrefixCode::single(sym[0]);
    std::vector<std::uint8_t> lengths(alphabet_size, 0);
    if (nsym == 2) {
        lengths[sym[0]] = lengths[sym[1]] = 1;
    } else if (nsym == 3) {
        lengths[sym[0]] = 1;
        lengths[sym[1]] = lengths[sym[2]] = 2;
    } else if (in.bits(1) == 0) {
        for (unsigned i = 0; i < 4; ++i) lengths[sym[i]] = 2;
    } else {
        lengths[sym[0]] = 1;
        lengths[sym[1]] = 2;
        lengths[sym[2]] = lengths[sym[3]] = 3;
    }
    return PrefixCode::from_lengths(lengths);
}

// Section 3.5: code lengths coded with a code-length code.
PrefixCode read_complex_code(BitReader &in, unsigned alphabet_size, unsigned hskip) {
    static constexpr std::array<std::uint8_t, 18> order{1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    std::array<std::uint8_t, 18> cl_lengths{};
    int space = 32;
    unsigned nonzero = 0;
    for (unsigned i = hskip; i < order.size(); ++i) {
        // The fixed code for code-length-code lengths: 00 = 0, 0111 = 1,
        // 011 = 2, 10 = 3, 01 = 4, 1111 = 5 (bits read right to left).
        unsigned v;
        const auto p = in.peek(4);
        switch (p & 3) {
        case 0: v = 0; in.skip(2); break;
        case 2: v = 3; in.skip(2); break;
        case 1: v = 4; in.skip(2); break;
        default: // ...11
            if ((p & 4) == 0) {
                v = 2;
                in.skip(3);
            } else if ((p & 8) == 0) {
                v = 1;
                in.skip(4);
            } else {
                v = 5;
                in.skip(4);
            }
        }
        cl_lengths[order[i]] = static_cast<std::uint8_t>(v);
        if (v) {
            space -= 32 >> v;
            ++nonzero;
            if (space <= 0) break;
        }
    }
    if (nonzero != 1 && space != 0) invalid("incomplete code-length code");
    const auto cl_code = PrefixCode::from_lengths(cl_lengths);

    std::vector<std::uint8_t> lengths(alphabet_size, 0);
    unsigned symbol = 0;
    unsigned prev_len = 8;
    unsigned repeat = 0;
    unsigned repeat_len = 0;
    int left = 32768;
    while (symbol < alphabet_size && left > 0) {
        const unsigned code = cl_code.read(in);
        if (code < 16) {
            repeat = 0;
            lengths[symbol++] = static_cast<std::uint8_t>(code);
            if (code) {
                prev_len = code;
                left -= 32768 >> code;
            }
            continue;
        }
        const unsigned extra = code == 16 ? 2 : 3;
        const unsigned new_len = code == 16 ? prev_len : 0;
        if (repeat_len != new_len) {
            repeat = 0;
            repeat_len = new_len;
        }
        const unsigned old = repeat;
        if (repeat > 0) {
            if (repeat - 2 > (1u << 16)) invalid("repeat too long");
            repeat = (repeat - 2) << extra;
        }
        repeat += in.bits(extra) + 3;
        const unsigned delta = repeat - old;
        if (delta > alphabet_size - symbol) invalid("code lengths run past the alphabet");
        for (unsigned k = 0; k < delta; ++k) lengths[symbol++] = static_cast<std::uint8_t>(repeat_len);
        if (repeat_len) left -= static_cast<int>(delta) * (32768 >> repeat_len);
    }
    if (left != 0) invalid("incomplete or oversubscribed prefix code");
    return PrefixCode::from_lengths(lengths);
}

PrefixCode read_prefix_code(BitReader &in, unsigned alphabet_size) {
    const unsigned hskip = in.bits(2);
    if (hskip == 1) return read_simple_code(in, alphabet_size);
    return read_complex_code(in, alphabet_size, hskip);
}

// Section 9.2: values 1 to 256.
unsigned read_var_uint8(BitReader &in) {
    if (!in.bits(1)) return 1;
    const unsigned n = in.bits(3);
    if (n == 0) return 2;
    return 1 + (1u << n) + in.bits(n);
}

// ---------------------------------------------------------------------------
// Fixed tables

struct Range {
    std::uint32_t base;
    std::uint8_t bits;
};

constexpr std::array<Range, 26> kBlockCount{{
    {1, 2}, {5, 2}, {9, 2}, {13, 2}, {17, 3}, {25, 3}, {33, 3}, {41, 3}, {49, 4}, {65, 4}, {81, 4}, {97, 4}, {113, 5},
    {145, 5}, {177, 5}, {209, 5}, {241, 6}, {305, 6}, {369, 7}, {497, 8}, {753, 9}, {1265, 10}, {2289, 11}, {4337, 12},
    {8433, 13}, {16625, 24},
}};

constexpr std::array<Range, 24> kInsert{{
    {0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}, {6, 1}, {8, 1}, {10, 2}, {14, 2}, {18, 3}, {26, 3},
    {34, 4}, {50, 4}, {66, 5}, {98, 5}, {130, 6}, {194, 7}, {322, 8}, {578, 9}, {1090, 10}, {2114, 12}, {6210, 14}, {22594, 24},
}};

constexpr std::array<Range, 24> kCopy{{
    {2, 0}, {3, 0}, {4, 0}, {5, 0}, {6, 0}, {7, 0}, {8, 0}, {9, 0}, {10, 1}, {12, 1}, {14, 2}, {18, 2},
    {22, 3}, {30, 3}, {38, 4}, {54, 4}, {70, 5}, {102, 5}, {134, 6}, {198, 7}, {326, 8}, {582, 9}, {1094, 10}, {2118, 24},
}};

// Section 5: the insert and copy length code ranges of each block of 64
// command codes; the first two blocks use the last distance implicitly.
struct CommandCell {
    std::uint8_t insert;
    std::uint8_t copy;
};
constexpr std::array<CommandCell, 11> kCells{{{0, 0}, {0, 1}, {0, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 2}, {2, 0}, {1, 2}, {2, 1}, {2, 2}}};

// Section 7.1: literal context lookup tables.
constexpr std::array<std::uint8_t, 256> kUtf8Last{{
    0,  0,  0,  0,  0,  0,  0,  0,  0,  4,  4,  0,  0,  4,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    8,  12, 16, 12, 12, 20, 12, 16, 24, 28, 12, 12, 32, 12, 36, 12, 44, 44, 44, 44, 44, 44, 44, 44, 44, 44, 32, 32, 24, 40, 28, 12,
    12, 48, 52, 52, 52, 48, 52, 52, 52, 48, 52, 52, 52, 52, 52, 48, 52, 52, 52, 52, 52, 48, 52, 52, 52, 52, 52, 24, 12, 28, 12, 12,
    12, 56, 60, 60, 60, 56, 60, 60, 60, 56, 60, 60, 60, 60, 60, 56, 60, 60, 60, 60, 60, 56, 60, 60, 60, 60, 60, 24, 12, 28, 12, 0,
    0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,
    0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,  0,  1,
    2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,
    2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,  2,  3,
}};
constexpr std::array<std::uint8_t, 256> kUtf8SecondLast{{
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1,
    1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1,
    1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 1, 1, 1, 1, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
}};

// Signed mode: 0 for 0, then classes by magnitude, 7 for 255.
constexpr std::uint8_t signed_class(std::uint8_t b) {
    return b == 0 ? 0 : b < 16 ? 1 : b < 64 ? 2 : b < 128 ? 3 : b < 192 ? 4 : b < 240 ? 5 : b < 255 ? 6 : 7;
}

std::uint8_t literal_context(unsigned mode, std::uint8_t p1, std::uint8_t p2) {
    switch (mode) {
    case 0: return p1 & 0x3f;
    case 1: return p1 >> 2;
    case 2: return kUtf8Last[p1] | kUtf8SecondLast[p2];
    default: return static_cast<std::uint8_t>((signed_class(p1) << 3) | signed_class(p2));
    }
}

// Section 8: words of each length, with log2 of their count.
constexpr std::array<std::uint8_t, 25> kDictBits{0, 0, 0, 0, 10, 10, 11, 11, 10, 10, 10, 10, 10, 9, 9, 8, 7, 7, 8, 7, 7, 6, 6, 5, 5};

constexpr std::array<std::uint32_t, 25> dict_offsets() {
    std::array<std::uint32_t, 25> off{};
    std::uint32_t at = 0;
    for (unsigned len = 4; len < 25; ++len) {
        off[len] = at;
        at += len << kDictBits[len];
    }
    return off;
}
constexpr auto kDictOffset = dict_offsets();
static_assert(kDictOffset[24] + (24u << 5) == sizeof(dictionary_bytes));

// Appendix B: the 121 word transforms.
enum Kind : std::uint8_t { kIdentity, kOmitLast, kUppercaseFirst, kUppercaseAll, kOmitFirst };
struct Transform {
    std::string_view prefix;
    Kind kind;
    std::uint8_t n; // bytes omitted
    std::string_view suffix;
};
constexpr std::array<Transform, 121> kTransforms{{
    {"", kIdentity, 0, ""},          {"", kIdentity, 0, " "},           {" ", kIdentity, 0, " "},
    {"", kOmitFirst, 1, ""},         {"", kUppercaseFirst, 0, " "},     {"", kIdentity, 0, " the "},
    {" ", kIdentity, 0, ""},         {"s ", kIdentity, 0, " "},         {"", kIdentity, 0, " of "},
    {"", kUppercaseFirst, 0, ""},    {"", kIdentity, 0, " and "},       {"", kOmitFirst, 2, ""},
    {"", kOmitLast, 1, ""},          {", ", kIdentity, 0, " "},         {"", kIdentity, 0, ", "},
    {" ", kUppercaseFirst, 0, " "},  {"", kIdentity, 0, " in "},        {"", kIdentity, 0, " to "},
    {"e ", kIdentity, 0, " "},       {"", kIdentity, 0, "\""},          {"", kIdentity, 0, "."},
    {"", kIdentity, 0, "\">"},       {"", kIdentity, 0, "\n"},          {"", kOmitLast, 3, ""},
    {"", kIdentity, 0, "]"},         {"", kIdentity, 0, " for "},       {"", kOmitFirst, 3, ""},
    {"", kOmitLast, 2, ""},          {"", kIdentity, 0, " a "},         {"", kIdentity, 0, " that "},
    {" ", kUppercaseFirst, 0, ""},   {"", kIdentity, 0, ". "},          {".", kIdentity, 0, ""},
    {" ", kIdentity, 0, ", "},       {"", kOmitFirst, 4, ""},           {"", kIdentity, 0, " with "},
    {"", kIdentity, 0, "'"},         {"", kIdentity, 0, " from "},      {"", kIdentity, 0, " by "},
    {"", kOmitFirst, 5, ""},         {"", kOmitFirst, 6, ""},           {" the ", kIdentity, 0, ""},
    {"", kOmitLast, 4, ""},          {"", kIdentity, 0, ". The "},      {"", kUppercaseAll, 0, ""},
    {"", kIdentity, 0, " on "},      {"", kIdentity, 0, " as "},        {"", kIdentity, 0, " is "},
    {"", kOmitLast, 7, ""},          {"", kOmitLast, 1, "ing "},        {"", kIdentity, 0, "\n\t"},
    {"", kIdentity, 0, ":"},         {" ", kIdentity, 0, ". "},         {"", kIdentity, 0, "ed "},
    {"", kOmitFirst, 9, ""},         {"", kOmitFirst, 7, ""},           {"", kOmitLast, 6, ""},
    {"", kIdentity, 0, "("},         {"", kUppercaseFirst, 0, ", "},    {"", kOmitLast, 8, ""},
    {"", kIdentity, 0, " at "},      {"", kIdentity, 0, "ly "},         {" the ", kIdentity, 0, " of "},
    {"", kOmitLast, 5, ""},          {"", kOmitLast, 9, ""},            {" ", kUppercaseFirst, 0, ", "},
    {"", kUppercaseFirst, 0, "\""},  {".", kIdentity, 0, "("},          {"", kUppercaseAll, 0, " "},
    {"", kUppercaseFirst, 0, "\">"}, {"", kIdentity, 0, "=\""},         {" ", kIdentity, 0, "."},
    {".com/", kIdentity, 0, ""},     {" the ", kIdentity, 0, " of the "}, {"", kUppercaseFirst, 0, "'"},
    {"", kIdentity, 0, ". This "},   {"", kIdentity, 0, ","},           {".", kIdentity, 0, " "},
    {"", kUppercaseFirst, 0, "("},   {"", kUppercaseFirst, 0, "."},     {"", kIdentity, 0, " not "},
    {" ", kIdentity, 0, "=\""},      {"", kIdentity, 0, "er "},         {" ", kUppercaseAll, 0, " "},
    {"", kIdentity, 0, "al "},       {" ", kUppercaseAll, 0, ""},       {"", kIdentity, 0, "='"},
    {"", kUppercaseAll, 0, "\""},    {"", kUppercaseFirst, 0, ". "},    {" ", kIdentity, 0, "("},
    {"", kIdentity, 0, "ful "},      {" ", kUppercaseFirst, 0, ". "},   {"", kIdentity, 0, "ive "},
    {"", kIdentity, 0, "less "},     {"", kUppercaseAll, 0, "'"},       {"", kIdentity, 0, "est "},
    {" ", kUppercaseFirst, 0, "."},  {"", kUppercaseAll, 0, "\">"},     {" ", kIdentity, 0, "='"},
    {"", kUppercaseFirst, 0, ","},   {"", kIdentity, 0, "ize "},        {"", kUppercaseAll, 0, "."},
    {"\xc2\xa0", kIdentity, 0, ""},  {" ", kIdentity, 0, ","},          {"", kUppercaseFirst, 0, "=\""},
    {"", kUppercaseAll, 0, "=\""},   {"", kIdentity, 0, "ous "},        {"", kUppercaseAll, 0, ", "},
    {"", kUppercaseFirst, 0, "='"},  {" ", kUppercaseFirst, 0, ","},    {" ", kUppercaseAll, 0, "=\""},
    {" ", kUppercaseAll, 0, ", "},   {"", kUppercaseAll, 0, ","},       {"", kUppercaseAll, 0, "("},
    {"", kUppercaseAll, 0, ". "},    {" ", kUppercaseAll, 0, "."},      {"", kUppercaseAll, 0, "='"},
    {" ", kUppercaseAll, 0, ". "},   {" ", kUppercaseFirst, 0, "=\""},  {" ", kUppercaseAll, 0, "='"},
    {" ", kUppercaseFirst, 0, "='"},
}};

// Section 8: upper-cases one UTF-8 character in place, returning its length.
std::size_t uppercase_one(std::uint8_t *p, std::size_t left) {
    if (p[0] < 0xc0) {
        if (p[0] >= 'a' && p[0] <= 'z') p[0] ^= 32;
        return 1;
    }
    if (p[0] < 0xe0) {
        if (left > 1) p[1] ^= 32;
        return std::min<std::size_t>(2, left);
    }
    if (left > 2) p[2] ^= 5;
    return std::min<std::size_t>(3, left);
}

// ---------------------------------------------------------------------------

struct BlockSwitch {
    unsigned count = 1;    // NBLTYPES
    PrefixCode type_code;  // alphabet count + 2
    PrefixCode len_code;   // alphabet 26
    unsigned type = 0;
    unsigned second_last = 1;
    std::uint32_t left = 0; // symbols left in the current block

    void start(BitReader &in) {
        count = read_var_uint8(in);
        type = 0;
        second_last = 1;
        if (count >= 2) {
            type_code = read_prefix_code(in, count + 2);
            len_code = read_prefix_code(in, 26);
            left = read_length(in);
        } else {
            left = 0xffffffffu;
        }
    }
    std::uint32_t read_length(BitReader &in) const {
        const auto &r = kBlockCount[len_code.read(in)];
        return r.base + in.bits(r.bits);
    }
    // Called before each symbol of this category; true when the block type changed.
    bool next(BitReader &in) {
        if (count < 2) return false;
        if (left != 0) {
            --left;
            return false;
        }
        const unsigned code = type_code.read(in);
        unsigned t = code == 0 ? second_last : code == 1 ? type + 1 : code - 2;
        if (t >= count) t -= count;
        second_last = type;
        type = t;
        left = read_length(in) - 1;
        return true;
    }
};

std::vector<std::uint8_t> read_context_map(BitReader &in, std::size_t size, unsigned trees) {
    std::vector<std::uint8_t> map(size, 0);
    if (trees < 2) return map;
    unsigned rlemax = 0;
    if (in.bits(1)) rlemax = in.bits(4) + 1;
    const auto code = read_prefix_code(in, trees + rlemax);
    for (std::size_t i = 0; i < size;) {
        const unsigned c = code.read(in);
        if (c == 0) {
            map[i++] = 0;
        } else if (c <= rlemax) {
            const std::size_t reps = (std::size_t{1} << c) + in.bits(c);
            if (reps > size - i) invalid("context map run too long");
            i += reps; // already zero
        } else {
            map[i++] = static_cast<std::uint8_t>(c - rlemax);
        }
    }
    if (in.bits(1)) {
        // Inverse move-to-front transform.
        std::array<std::uint8_t, 256> mtf{};
        for (unsigned i = 0; i < 256; ++i) mtf[i] = static_cast<std::uint8_t>(i);
        for (auto &v : map) {
            const std::uint8_t index = v;
            const std::uint8_t value = mtf[index];
            v = value;
            std::memmove(mtf.data() + 1, mtf.data(), index);
            mtf[0] = value;
        }
    }
    for (auto v : map)
        if (v >= trees) invalid("context map refers to a missing prefix code");
    return map;
}

class Decoder {
public:
    Decoder(std::span<const std::uint8_t> input, std::size_t max_output) : in_(input), max_output_(max_output) {}

    std::vector<std::uint8_t> run() {
        read_window();
        for (;;) {
            const bool last = in_.bits(1);
            if (last && in_.bits(1)) break; // ISLASTEMPTY
            const unsigned nibbles = in_.bits(2);
            if (nibbles == 3) {
                metadata();
                if (last) break;
                continue;
            }
            std::uint32_t length = 0;
            for (unsigned i = 0; i < nibbles + 4; ++i) {
                const auto nib = in_.bits(4);
                if (i == nibbles + 3 && nibbles > 0 && nib == 0) invalid("meta-block length with a leading zero nibble");
                length |= nib << (4 * i);
            }
            ++length;
            if (length > max_output_ - out_.size()) invalid("output larger than allowed");
            const bool uncompressed = !last && in_.bits(1);
            if (uncompressed) {
                in_.align_zero();
                const auto at = out_.size();
                out_.resize(at + length);
                in_.copy_bytes(out_.data() + at, length);
            } else {
                compressed(length);
            }
            if (last) break;
        }
        // As in the reference decoder, the last byte is padded with zeros
        // and nothing may follow the stream.
        in_.align_zero();
        if (!in_.at_end()) invalid("data after the end of the stream");
        return std::move(out_);
    }

private:
    // Section 9.1: the sliding window size.
    void read_window() {
        unsigned wbits;
        if (in_.bits(1) == 0) {
            wbits = 16;
        } else {
            const unsigned n = in_.bits(3);
            if (n != 0) {
                wbits = 17 + n;
            } else {
                const unsigned m = in_.bits(3);
                if (m == 1) invalid("large-window streams are not Brotli (RFC 7932) streams");
                wbits = m == 0 ? 17 : 8 + m;
            }
        }
        window_ = (std::size_t{1} << wbits) - 16;
    }

    void metadata() {
        if (in_.bits(1)) invalid("reserved bit set");
        const unsigned nbytes = in_.bits(2);
        std::size_t skip = 0;
        for (unsigned i = 0; i < nbytes; ++i) {
            const auto b = in_.bits(8);
            if (i == nbytes - 1 && nbytes > 1 && b == 0) invalid("metadata length with a leading zero byte");
            skip |= std::size_t{b} << (8 * i);
        }
        if (nbytes) ++skip;
        in_.align_zero();
        in_.skip_bytes(skip);
    }

    void compressed(std::uint32_t length) {
        BlockSwitch lit, cmd, dist;
        lit.start(in_);
        cmd.start(in_);
        dist.start(in_);
        const unsigned npostfix = in_.bits(2);
        const unsigned ndirect = in_.bits(4) << npostfix;
        std::vector<std::uint8_t> modes(lit.count);
        for (auto &m : modes) m = static_cast<std::uint8_t>(in_.bits(2));
        const unsigned lit_trees = read_var_uint8(in_);
        const auto lit_map = read_context_map(in_, std::size_t{64} * lit.count, lit_trees);
        const unsigned dist_trees = read_var_uint8(in_);
        const auto dist_map = read_context_map(in_, std::size_t{4} * dist.count, dist_trees);
        std::vector<PrefixCode> lit_codes, cmd_codes, dist_codes;
        lit_codes.reserve(lit_trees);
        for (unsigned i = 0; i < lit_trees; ++i) lit_codes.push_back(read_prefix_code(in_, 256));
        cmd_codes.reserve(cmd.count);
        for (unsigned i = 0; i < cmd.count; ++i) cmd_codes.push_back(read_prefix_code(in_, 704));
        const unsigned dist_alphabet = 16 + ndirect + (48u << npostfix);
        dist_codes.reserve(dist_trees);
        for (unsigned i = 0; i < dist_trees; ++i) dist_codes.push_back(read_prefix_code(in_, dist_alphabet));

        std::uint32_t left = length;
        const std::uint8_t *lit_slice = lit_map.data();
        unsigned mode = modes[0];
        out_.reserve(out_.size() + length);
        // The literal context continues from the bytes before this meta-block.
        const auto n = out_.size();
        p1_ = n >= 1 ? out_[n - 1] : 0;
        p2_ = n >= 2 ? out_[n - 2] : 0;
        while (left > 0) {
            cmd.next(in_);
            const unsigned code = cmd_codes[cmd.type].read(in_);
            const auto &cell = kCells[code >> 6];
            const auto &ins = kInsert[cell.insert * 8 + ((code >> 3) & 7)];
            const auto &cpy = kCopy[cell.copy * 8 + (code & 7)];
            const std::uint32_t insert_len = ins.base + in_.bits(ins.bits);
            const std::uint32_t copy_len = cpy.base + in_.bits(cpy.bits);
            if (insert_len > left) invalid("insert longer than the meta-block");
            for (std::uint32_t i = 0; i < insert_len; ++i) {
                if (lit.next(in_)) {
                    lit_slice = lit_map.data() + std::size_t{64} * lit.type;
                    mode = modes[lit.type];
                }
                const auto ctx = literal_context(mode, p1_, p2_);
                const auto byte = static_cast<std::uint8_t>(lit_codes[lit_slice[ctx]].read(in_));
                out_.push_back(byte);
                p2_ = p1_;
                p1_ = byte;
            }
            left -= insert_len;
            if (left == 0) break;

            std::uint32_t distance;
            bool from_ring_last = false;
            if (code < 128) {
                distance = ring_[ring_at_ & 3];
                from_ring_last = true;
            } else {
                dist.next(in_);
                const unsigned dctx = copy_len > 4 ? 3 : copy_len - 2;
                const unsigned dcode = dist_codes[dist_map[std::size_t{4} * dist.type + dctx]].read(in_);
                if (dcode < 16) {
                    distance = special_distance(dcode);
                    from_ring_last = dcode == 0;
                } else if (dcode < 16 + ndirect) {
                    distance = dcode - 15;
                } else {
                    const unsigned v = dcode - ndirect - 16;
                    const unsigned ndistbits = 1 + (v >> (npostfix + 1));
                    const unsigned hcode = v >> npostfix;
                    const unsigned lcode = v & ((1u << npostfix) - 1);
                    const std::uint64_t offset = ((std::uint64_t{2} + (hcode & 1)) << ndistbits) - 4;
                    const std::uint64_t d = ((offset + in_.bits(ndistbits)) << npostfix) + lcode + ndirect + 1;
                    if (d > 0xffffffffu) invalid("distance too large");
                    distance = static_cast<std::uint32_t>(d);
                }
            }
            const std::size_t max_distance = std::min(window_, out_.size());
            if (distance > max_distance) {
                left -= dictionary_word(copy_len, distance - max_distance - 1, left);
            } else {
                if (copy_len > left) invalid("copy longer than the meta-block");
                const auto at = out_.size();
                out_.resize(at + copy_len);
                std::uint8_t *dst = out_.data() + at;
                const std::uint8_t *src = dst - distance;
                if (distance >= copy_len) {
                    std::memcpy(dst, src, copy_len);
                } else {
                    // Overlapping copies repeat the last `distance` bytes.
                    for (std::uint32_t i = 0; i < copy_len; ++i) dst[i] = src[i];
                }
                left -= copy_len;
                if (!from_ring_last) {
                    ring_[++ring_at_ & 3] = distance;
                }
            }
            const auto size = out_.size();
            p1_ = size >= 1 ? out_[size - 1] : 0;
            p2_ = size >= 2 ? out_[size - 2] : 0;
        }
    }

    // Section 4: distance codes 0 to 15 refer to recent distances.
    std::uint32_t special_distance(unsigned dcode) const {
        static constexpr std::array<std::uint8_t, 16> back{0, 1, 2, 3, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1};
        static constexpr std::array<std::int8_t, 16> delta{0, 0, 0, 0, -1, 1, -2, 2, -3, 3, -1, 1, -2, 2, -3, 3};
        const std::int64_t d = std::int64_t{ring_[(ring_at_ - back[dcode]) & 3]} + delta[dcode];
        if (d <= 0) invalid("distance not positive");
        return static_cast<std::uint32_t>(d);
    }

    // Section 8: a reference past the window is a dictionary word.
    std::uint32_t dictionary_word(std::uint32_t length, std::size_t word_id, std::uint32_t left) {
        if (length < 4 || length > 24) invalid("dictionary reference with a length outside 4 to 24");
        const unsigned nbits = kDictBits[length];
        const std::size_t index = word_id & ((std::size_t{1} << nbits) - 1);
        const std::size_t transform_id = word_id >> nbits;
        if (transform_id >= kTransforms.size()) invalid("dictionary reference with an unknown transform");
        const auto &t = kTransforms[transform_id];
        const std::uint8_t *word = dictionary_bytes + kDictOffset[length] + index * length;
        std::size_t begin = 0;
        std::size_t end = length;
        if (t.kind == kOmitFirst) begin = std::min<std::size_t>(t.n, length);
        if (t.kind == kOmitLast) end = length > t.n ? length - t.n : 0;
        const std::size_t total = t.prefix.size() + (end - begin) + t.suffix.size();
        if (total > left) invalid("dictionary word longer than the meta-block");
        const auto at = out_.size();
        out_.insert(out_.end(), t.prefix.begin(), t.prefix.end());
        const auto word_at = out_.size();
        out_.insert(out_.end(), word + begin, word + end);
        if (t.kind == kUppercaseFirst && end > begin) {
            uppercase_one(out_.data() + word_at, end - begin);
        } else if (t.kind == kUppercaseAll) {
            std::size_t i = word_at;
            const std::size_t stop = word_at + (end - begin);
            while (i < stop) i += uppercase_one(out_.data() + i, stop - i);
        }
        out_.insert(out_.end(), t.suffix.begin(), t.suffix.end());
        return static_cast<std::uint32_t>(out_.size() - at);
    }

    BitReader in_;
    std::size_t max_output_;
    std::size_t window_ = 0;
    std::vector<std::uint8_t> out_;
    std::uint8_t p1_ = 0, p2_ = 0;
    // The four most recent distances; ring_[ring_at_ & 3] is the last one.
    std::array<std::uint32_t, 4> ring_{16, 15, 11, 4};
    unsigned ring_at_ = 3;
};

} // namespace

std::vector<std::uint8_t> decode(std::span<const std::uint8_t> input, std::size_t max_output) {
    return Decoder(input, max_output).run();
}

std::span<const std::uint8_t> dictionary() noexcept { return {dictionary_bytes, sizeof(dictionary_bytes)}; }

} // namespace glyphometry::brotli
