#pragma once

#include <openssl/evp.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace glyphometry::tyq {
inline constexpr std::size_t key_record_size = 84;
using Key = std::array<std::uint8_t, 32>;
using Signature = std::array<std::uint8_t, 64>;
struct LocalKey { std::string encrypted; Key public_key; };

using Pkey = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
LocalKey generate_key(std::string_view password);
LocalKey generate_authority(std::string_view password);
enum class SigningRole { publisher, authority };
LocalKey generate_receiver(std::string_view password);
Pkey unlock_receiver(std::string_view encrypted, std::string_view password);
Key extract(EVP_PKEY *key);

// The password is needed only during construction. The provider owns the
// private material until this noncopyable handle goes out of scope.
class SigningKey {
public:
    SigningKey(std::string_view encrypted, std::string_view password, SigningRole role = SigningRole::publisher);
    [[nodiscard]] Key public_key() const;
    [[nodiscard]] Signature sign(std::span<const std::uint8_t> message) const;
private:
    Pkey key_;
    SigningRole role_;
};

bool verify(const Key &, std::span<const std::uint8_t> message, const Signature &);
} // namespace glyphometry::tyq
