#include "deflate.hpp"

#include "crc32.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>

// DEFLATE as RFC 1951 specifies it: stored blocks (section 3.2.4), fixed
// prefix codes (3.2.6) and dynamic ones (3.2.7), inside the zlib (RFC 1950)
// and gzip (RFC 1952) wrappers.

namespace glyphometry::deflate {
namespace {

[[noreturn]] void invalid(const char *why) { throw std::runtime_error(std::string("Invalid DEFLATE stream: ") + why); }

// Bits are read from the least significant end of each byte.
class BitReader {
  public:
    explicit BitReader(std::span<const std::uint8_t> in) : in_(in) {}

    // Past the end of the input the peeked bits are zero; skip() refuses them.
    std::uint32_t peek(unsigned n) {
        for (; available_ < n && next_ < in_.size(); available_ += 8)
            bits_ |= std::uint64_t{in_[next_++]} << available_;
        return static_cast<std::uint32_t>(bits_ & ((std::uint64_t{1} << n) - 1));
    }
    void skip(unsigned n) {
        if (n > available_)
            invalid("truncated");
        bits_ >>= n;
        available_ -= n;
    }
    std::uint32_t read(unsigned n) {
        const auto value = peek(n);
        skip(n);
        return value;
    }
    // Returns the bytes from the next byte boundary on.
    std::span<const std::uint8_t> bytes() {
        skip(available_ % 8);
        next_ -= available_ / 8;
        bits_ = available_ = 0;
        return in_.subspan(next_);
    }
    void skip_bytes(std::size_t n) { next_ += n; }

  private:
    std::span<const std::uint8_t> in_;
    std::size_t next_ = 0;
    std::uint64_t bits_ = 0;
    unsigned available_ = 0;
};

constexpr unsigned max_length = 15, fast_bits = 9;

// A canonical prefix code. Codes of up to 9 bits are read from a table,
// longer ones a bit at a time by counting the codes of each length.
class PrefixCode {
  public:
    explicit PrefixCode(std::span<const std::uint8_t> lengths) {
        for (const auto length : lengths)
            ++count_[length];
        count_[0] = 0;
        int left = 1;
        for (unsigned length = 1; length <= max_length; ++length) {
            left = left * 2 - count_[length];
            if (left < 0)
                invalid("oversubscribed prefix code");
        }
        // Only a code with a single symbol may leave code space unused.
        complete_ = left == 0;
        std::array<std::uint16_t, max_length + 2> start{};
        for (unsigned length = 1; length <= max_length; ++length)
            start[length + 1] = static_cast<std::uint16_t>(start[length] + count_[length]);
        symbols_.resize(start[max_length + 1]);
        auto place = start;
        for (std::size_t s = 0; s < lengths.size(); ++s)
            if (lengths[s])
                symbols_[place[lengths[s]]++] = static_cast<std::uint16_t>(s);

        unsigned code = 0;
        for (unsigned length = 1; length <= fast_bits; ++length, code *= 2)
            for (unsigned k = 0; k < count_[length]; ++k, ++code) {
                unsigned reversed = 0;
                for (unsigned bit = 0; bit < length; ++bit)
                    reversed |= ((code >> bit) & 1) << (length - 1 - bit);
                for (unsigned i = reversed; i < fast_.size(); i += 1u << length)
                    fast_[i] = {symbols_[start[length] + k], static_cast<std::uint8_t>(length)};
            }
    }

    std::size_t symbols() const { return symbols_.size(); }
    bool complete() const { return complete_; }

    unsigned read(BitReader &in) const {
        const auto bits = in.peek(max_length);
        if (const auto &entry = fast_[bits & (fast_.size() - 1)]; entry.length) {
            in.skip(entry.length);
            return entry.symbol;
        }
        unsigned code = 0, first = 0, index = 0;
        for (unsigned length = 1; length <= max_length; ++length) {
            code |= (bits >> (length - 1)) & 1;
            if (code - first < count_[length]) {
                in.skip(length);
                return symbols_[index + code - first];
            }
            index += count_[length];
            first = (first + count_[length]) * 2;
            code *= 2;
        }
        invalid("unassigned code");
    }

  private:
    struct Entry {
        std::uint16_t symbol = 0;
        std::uint8_t length = 0; // zero when the code is longer or unassigned
    };
    std::array<std::uint16_t, max_length + 1> count_{};
    std::vector<std::uint16_t> symbols_;
    std::array<Entry, 1u << fast_bits> fast_{};
    bool complete_ = false;
};

struct Codes {
    PrefixCode literals, distances;
};

const Codes &fixed_codes() {
    static const Codes codes = [] {
        std::array<std::uint8_t, 288> literals{};
        std::fill(literals.begin(), literals.begin() + 144, 8);
        std::fill(literals.begin() + 144, literals.begin() + 256, 9);
        std::fill(literals.begin() + 256, literals.begin() + 280, 7);
        std::fill(literals.begin() + 280, literals.end(), 8);
        std::array<std::uint8_t, 32> distances{};
        distances.fill(5);
        return Codes{PrefixCode(literals), PrefixCode(distances)};
    }();
    return codes;
}

Codes read_codes(BitReader &in) {
    const unsigned literals = in.read(5) + 257, distances = in.read(5) + 1, lengths = in.read(4) + 4;
    if (literals > 286 || distances > 30)
        invalid("too many symbols");
    constexpr std::array<std::uint8_t, 19> order{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    std::array<std::uint8_t, 19> length_lengths{};
    for (unsigned i = 0; i < lengths; ++i)
        length_lengths[order[i]] = static_cast<std::uint8_t>(in.read(3));
    const PrefixCode length_code(length_lengths);
    if (!length_code.complete())
        invalid("incomplete code of lengths");

    std::array<std::uint8_t, 286 + 30> all{};
    for (unsigned at = 0; at < literals + distances;) {
        const auto symbol = length_code.read(in);
        if (symbol < 16) {
            all[at++] = static_cast<std::uint8_t>(symbol);
            continue;
        }
        if (symbol == 16 && at == 0)
            invalid("repeated length without a previous one");
        const std::uint8_t value = symbol == 16 ? all[at - 1] : 0;
        const unsigned times = symbol == 16 ? 3 + in.read(2) : symbol == 17 ? 3 + in.read(3) : 11 + in.read(7);
        if (times > literals + distances - at)
            invalid("repeated length beyond the symbols");
        std::fill_n(all.begin() + at, times, value);
        at += times;
    }
    if (!all[256])
        invalid("no end of block code");
    const auto lengths_of = std::span<const std::uint8_t>(all);
    Codes codes{PrefixCode(lengths_of.first(literals)), PrefixCode(lengths_of.subspan(literals, distances))};
    for (const auto *code : {&codes.literals, &codes.distances})
        if (!code->complete() && code->symbols() > 1)
            invalid("incomplete prefix code");
    return codes;
}

void read_block(BitReader &in, const Codes &codes, std::vector<std::uint8_t> &out, std::size_t max_size) {
    constexpr std::array<std::uint16_t, 29> length_base{3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                                        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    constexpr std::array<std::uint8_t, 29> length_extra{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    constexpr std::array<std::uint16_t, 30> distance_base{1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                                          33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                                          1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    for (;;) {
        const auto symbol = codes.literals.read(in);
        if (symbol == 256)
            return;
        if (symbol < 256) {
            if (out.size() == max_size)
                invalid("more data than expected");
            out.push_back(static_cast<std::uint8_t>(symbol));
            continue;
        }
        if (symbol - 257 >= length_base.size())
            invalid("unknown length symbol");
        const std::size_t length = length_base[symbol - 257] + in.read(length_extra[symbol - 257]);
        const auto code = codes.distances.read(in);
        if (code >= distance_base.size())
            invalid("unknown distance symbol");
        const std::size_t distance = distance_base[code] + in.read(code < 2 ? 0 : code / 2 - 1);
        if (distance > out.size())
            invalid("distance before the start");
        if (length > max_size - out.size())
            invalid("more data than expected");
        // The source may overlap what is being written.
        for (std::size_t k = 0; k < length; ++k)
            out.push_back(out[out.size() - distance]);
    }
}

std::vector<std::uint8_t> inflate(BitReader &in, std::size_t max_size, std::size_t expected) {
    std::vector<std::uint8_t> out;
    out.reserve(expected);
    for (bool last = false; !last;) {
        last = in.read(1) != 0;
        switch (in.read(2)) {
        case 0: {
            const auto rest = in.bytes();
            if (rest.size() < 4)
                invalid("truncated");
            const std::size_t length = rest[0] | rest[1] << 8, inverse = rest[2] | rest[3] << 8;
            if ((length ^ inverse) != 0xFFFF)
                invalid("stored block length");
            if (length > rest.size() - 4)
                invalid("truncated");
            if (length > max_size - out.size())
                invalid("more data than expected");
            out.insert(out.end(), rest.begin() + 4, rest.begin() + 4 + static_cast<std::ptrdiff_t>(length));
            in.skip_bytes(4 + length);
            break;
        }
        case 1:
            read_block(in, fixed_codes(), out, max_size);
            break;
        case 2:
            read_block(in, read_codes(in), out, max_size);
            break;
        default:
            invalid("reserved block type");
        }
    }
    return out;
}

std::uint32_t adler32(std::span<const std::uint8_t> data) {
    std::uint32_t a = 1, b = 0;
    while (!data.empty()) {
        // As many steps as fit before either sum can overflow.
        const auto part = data.first(std::min<std::size_t>(data.size(), 5552));
        for (const auto byte : part)
            b += a += byte;
        a %= 65521;
        b %= 65521;
        data = data.subspan(part.size());
    }
    return b << 16 | a;
}

} // namespace

std::vector<std::uint8_t> decode_zlib(std::span<const std::uint8_t> input, std::size_t size) {
    if (input.size() < 6)
        invalid("truncated");
    const unsigned method = input[0], flags = input[1];
    if ((method & 15) != 8 || method >> 4 > 7 || (method << 8 | flags) % 31 || flags & 32)
        invalid("zlib header");
    BitReader in(input.subspan(2));
    auto out = inflate(in, size, size);
    if (out.size() != size)
        invalid("less data than expected");
    const auto rest = in.bytes();
    if (rest.size() < 4)
        invalid("truncated checksum");
    if (adler32(out) != (std::uint32_t{rest[0]} << 24 | rest[1] << 16 | rest[2] << 8 | rest[3]))
        invalid("checksum");
    return out;
}

std::vector<std::uint8_t> decode_gzip(std::span<const std::uint8_t> input, std::size_t max_size) {
    if (input.size() < 18 || input[0] != 0x1F || input[1] != 0x8B || input[2] != 8 || input[3] & 0xE0)
        invalid("gzip header");
    const unsigned flags = input[3];
    std::size_t at = 10;
    const auto need = [&](std::size_t n) {
        if (n > input.size() - at)
            invalid("truncated");
    };
    if (flags & 4) { // extra field
        need(2);
        const std::size_t length = input[at] | input[at + 1] << 8;
        at += 2;
        need(length);
        at += length;
    }
    for (const unsigned text : {8u, 16u}) // file name, comment
        if (flags & text) {
            while (need(1), input[at])
                ++at;
            ++at;
        }
    if (flags & 2) { // header checksum
        need(2);
        at += 2;
    }
    BitReader in(input.subspan(at));
    auto out = inflate(in, max_size, std::min(max_size, 4 * input.size()));
    const auto rest = in.bytes();
    if (rest.size() < 8)
        invalid("truncated checksum");
    if (detail::crc32(out) != (rest[0] | rest[1] << 8 | rest[2] << 16 | std::uint32_t{rest[3]} << 24))
        invalid("checksum");
    return out;
}

} // namespace glyphometry::deflate
