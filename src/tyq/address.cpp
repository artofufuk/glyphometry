#include <glyphometry/tyq.hpp>
#include <stdexcept>

namespace glyphometry::tyq {
namespace {
// Bech32m checksum, BIP 350. The TYQ profile has one fixed prefix,
// 52 data symbols for the raw public key and six checksum symbols.
constexpr std::string_view symbols = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

std::uint32_t step(std::uint32_t state, unsigned value) {
    constexpr std::uint32_t generator[] = {
        0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3
    };
    const auto high = state >> 25;
    auto next = ((state & 0x1ffffffu) << 5) ^ value;
    for (unsigned i = 0; i < 5; ++i)
        if (high & (1u << i))
            next ^= generator[i];
    return next;
}
} // namespace

std::string address(const PublicKey &key) {
    constexpr std::string_view prefix = "tyq";
    std::string result = "tyq1";
    std::uint32_t state = 1;
    for (char c : prefix)
        state = step(state, c >> 5);
    state = step(state, 0);
    for (char c : prefix)
        state = step(state, c & 31);
    std::uint32_t bits = 0;
    unsigned available = 0;
    for (auto byte : key) {
        bits = (bits << 8) | byte;
        available += 8;
        while (available >= 5) {
            available -= 5;
            const auto value = (bits >> available) & 31;
            result.push_back(symbols[value]);
            state = step(state, value);
        }
    }
    const auto last = (bits & 1) << 4;
    result.push_back(symbols[last]);
    state = step(state, last);
    for (int i = 0; i < 6; ++i)
        state = step(state, 0);
    state ^= 0x2bc830a3u;
    for (int i = 25; i >= 0; i -= 5)
        result.push_back(symbols[(state >> i) & 31]);
    return result;
}

PublicKey parse_address(std::string_view text) {
    if (text.size() != 62 || !text.starts_with("tyq1"))
        throw std::invalid_argument("Expected a lowercase tyq1 publisher address");
    if (text.substr(4).find_first_not_of(symbols) != text.npos)
        throw std::invalid_argument("Invalid TYQ address symbol");
    PublicKey key{};
    std::uint32_t bits = 0;
    unsigned available = 0, written = 0;
    for (const char c : text.substr(4, 52)) {
        const auto value = symbols.find(c);
        bits = (bits << 5) | static_cast<unsigned>(value);
        available += 5;
        if (available >= 8) {
            available -= 8;
            key[written++] = static_cast<std::uint8_t>(bits >> available);
        }
    }
    // Canonical re-encoding checks the four padding bits and checksum.
    if (address(key) != text)
        throw std::invalid_argument("Invalid TYQ address checksum or padding");
    return key;
}
} // namespace glyphometry::tyq
