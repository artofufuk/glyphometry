#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
namespace glyphometry::tyq {
using Key = std::array<std::uint8_t,32>;
using Signature = std::array<std::uint8_t,64>;
struct LocalKey { std::string encrypted; Key public_key; };
LocalKey generate_key(std::string_view password);
Key public_key(std::string_view encrypted, std::string_view password);
Signature sign(std::string_view encrypted, std::string_view password, std::span<const std::uint8_t> message);
bool verify(const Key &, std::span<const std::uint8_t> message, const Signature &);
}
