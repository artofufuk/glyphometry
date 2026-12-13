#include "crypto.hpp"
#include <glyphometry/tyq.hpp>

#include <openssl/err.h>
#include <iostream>
#include <type_traits>
#include <stdexcept>

namespace {
using namespace glyphometry::tyq;
void expect(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}

template<class F> void reject(F fn) {
    try {
        fn();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("Unexpected private key acceptance");
}

template<std::size_t N>
auto decode(const char (&text)[N]) {
    static_assert(N % 2 == 1);
    std::array<std::uint8_t, N/2> bytes{};
    constexpr std::string_view digits = "0123456789abcdef";
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const auto a = digits.find(text[2*i]), b = digits.find(text[2*i + 1]);
        expect(a < 16 && b < 16, "Bad test vector");
        bytes[i] = static_cast<std::uint8_t>(16*a + b);
    }
    return bytes;
}

void vectors() {
    // RFC 8032 section 7.1, PureEdDSA, empty message.
    const auto pub = decode("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    constexpr std::string_view expected = "tyq16adfsqvzky9t042tlmfujeq88g8wzuhnm2nzxfd0qgdx3ac82ydqgf5tse";
    expect(address(pub) == expected && parse_address(expected) == pub, "Bech32m address vector");
    auto sig = decode("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                      "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    expect(verify(pub, {}, sig), "RFC 8032 verification");
    sig.back() ^= 1;
    expect(!verify(pub, {}, sig), "Damaged signature accepted");
}

void key_limits() {
    static_assert(!std::is_copy_constructible_v<SigningKey>);
    for (const auto size : {12, 1024}) {
        const std::string password(size, 'x');
        const auto record = generate_key(password);
        const SigningKey unlocked(record.encrypted, password);
        expect(unlocked.public_key() == record.public_key, "Password boundary");
    }
    reject([] { generate_key(std::string(1025, 'x')); });
    reject([] { generate_key(std::string_view("sixsix\0sixsix", 13)); });
}

void keys() {
    constexpr std::string_view password = "only for the unit test";
    const auto a = generate_key(password), b = generate_key(password);
    expect(a.encrypted.size() == 84 && a.public_key != b.public_key && a.encrypted != b.encrypted, "Key generation");
    const SigningKey key(a.encrypted, password);
    expect(key.public_key() == a.public_key, "Recovery");
    const std::array<std::uint8_t, 3> message{1,0,2};
    const auto sig = key.sign(message);
    expect(verify(a.public_key, message, sig) && !verify(b.public_key, message, sig), "Signing identity");
    expect(!verify(a.public_key, {}, sig), "Message mismatch");
    reject([&] { generate_key("short"); });
    ERR_clear_error();
    reject([&] { (void)SigningKey(a.encrypted, "incorrect password"); });
    expect(ERR_peek_error() == 0, "Unexpected provider errors");
    ERR_raise(ERR_LIB_USER, 1);
    const auto original = ERR_peek_last_error();
    expect(original != 0 && verify(a.public_key, message, sig), "Preexisting provider errors");
    expect(!verify(b.public_key, message, sig), "Message accepted under another key");
    expect(ERR_get_error() == original && !ERR_peek_error(), "Changed host error queue");
    reject([&] { (void)SigningKey(a.encrypted + "x", password); });
    reject([&] { (void)SigningKey(a.encrypted.substr(0, 83), password); });
    for (const auto at : {0, 7, 8, 24, 36, 68, 83}) {
        auto changed = a.encrypted;
        changed[at] ^= 1;
        reject([&] { (void)SigningKey(changed, password); });
    }
}
} // namespace

int main() try {
    vectors();
    key_limits();
    keys();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
