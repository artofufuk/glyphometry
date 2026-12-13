#include "crypto.hpp"
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <memory>
#include <stdexcept>

namespace glyphometry::tyq {
namespace {
using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
using Digest = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

// Scope provider diagnostics to this operation. Preserve errors already
// queued on the calling thread by an embedding application.
struct ErrorScope {
    ErrorScope() { ERR_set_mark(); }
    ErrorScope(const ErrorScope &) = delete;
    ErrorScope &operator=(const ErrorScope &) = delete;
    ~ErrorScope() { ERR_pop_to_mark(); }
};

struct Secret {
    std::array<unsigned char, 32> bytes{};
    Secret() = default;
    Secret(const Secret &) = delete;
    Secret &operator=(const Secret &) = delete;
    ~Secret() { OPENSSL_cleanse(bytes.data(), bytes.size()); }
};

// Fixed v1 record. No input field controls memory cost, key size or algorithm.
struct KeyProfile {
    std::array<unsigned char, 8> magic;
    int type;
};
constexpr KeyProfile signing{{'T','Y','Q','K','E','Y',0,1}, EVP_PKEY_ED25519};
constexpr KeyProfile approving{{'G','M','A','K','E','Y',0,1}, EVP_PKEY_ED25519};
constexpr KeyProfile receiving{{'T','T','S','K','E','Y',0,1}, EVP_PKEY_X25519};
constexpr int salt = 8, nonce = salt + 16, body = nonce + 12, tag = body + 32;
using Record = std::array<unsigned char, tag + 16>;
static_assert(sizeof(Record) == key_record_size);

Cipher start(const Record &record, std::string_view pass, bool encrypt) {
    require(pass.size() >= 12 && pass.size() <= 1024 && pass.find('\0') == pass.npos,
            "Expected a password of 12 to 1024 bytes without NUL");
    Secret wrapping;
    require(EVP_PBE_scrypt(pass.data(), pass.size(), record.data() + salt, 16,
                131072, 8, 1, 256u * 1024 * 1024, wrapping.bytes.data(), 32) == 1, "scrypt failed");
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n{};
    require(ctx && EVP_CipherInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, wrapping.bytes.data(),
                record.data() + nonce, encrypt) == 1 &&
            EVP_CipherUpdate(ctx.get(), nullptr, &n, record.data(), body) == 1, "AES-GCM initialization failed");
    return ctx;
}

Pkey from_seed(const Secret &seed, const KeyProfile &profile) {
    Pkey key(EVP_PKEY_new_raw_private_key(profile.type, nullptr, seed.bytes.data(), 32), EVP_PKEY_free);
    require(key != nullptr, "Private key unavailable");
    return key;
}

} // namespace

Key extract(EVP_PKEY *key) {
    const ErrorScope errors;
    Key out{};
    std::size_t n = out.size();
    require(EVP_PKEY_get_raw_public_key(key, out.data(), &n) == 1 && n == out.size(), "Public key unavailable");
    return out;
}

namespace {
Pkey unlock(std::string_view data, std::string_view password, const KeyProfile &profile) {
    const ErrorScope errors;
    Record record{};
    require(data.size() == record.size(), "Invalid encrypted key length");
    std::copy(data.begin(), data.end(), record.begin());
    require(std::equal(profile.magic.begin(), profile.magic.end(), record.begin()), "Wrong key role or unknown key format");
    const auto ctx = start(record, password, false);
    Secret seed, tail;
    int n{};
    require(EVP_CipherUpdate(ctx.get(), seed.bytes.data(), &n, record.data() + body, 32) == 1 && n == 32 &&
            EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, 16, record.data() + tag) == 1 &&
            EVP_CipherFinal_ex(ctx.get(), tail.bytes.data(), &n) == 1 && n == 0,
            "Incorrect password or damaged private key");
    return from_seed(seed, profile);
}

LocalKey generate(std::string_view password, const KeyProfile &profile) {
    const ErrorScope errors;
    Record record{};
    std::copy(profile.magic.begin(), profile.magic.end(), record.begin());
    Secret seed, tail;
    require(RAND_priv_bytes(seed.bytes.data(), 32) == 1 && RAND_bytes(record.data() + salt, body - salt) == 1,
            "System randomness unavailable");
    const auto ctx = start(record, password, true);
    int n{};
    require(EVP_CipherUpdate(ctx.get(), record.data() + body, &n, seed.bytes.data(), 32) == 1 && n == 32 &&
            EVP_CipherFinal_ex(ctx.get(), tail.bytes.data(), &n) == 1 && n == 0 &&
            EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, record.data() + tag) == 1, "Key encryption failed");
    return {std::string(reinterpret_cast<const char *>(record.data()), record.size()), extract(from_seed(seed, profile).get())};
}
} // namespace

LocalKey generate_key(std::string_view password) { return generate(password, signing); }
LocalKey generate_authority(std::string_view password) { return generate(password, approving); }
LocalKey generate_receiver(std::string_view password) { return generate(password, receiving); }
Pkey unlock_receiver(std::string_view data, std::string_view password) {
    return unlock(data, password, receiving);
}

SigningKey::SigningKey(std::string_view data, std::string_view password, SigningRole role)
    : key_(unlock(data, password, role == SigningRole::authority ? approving : signing)), role_(role) {}

Key SigningKey::public_key() const {
    return extract(key_.get());
}

Signature SigningKey::sign(std::span<const std::uint8_t> message) const {
    constexpr std::array<std::uint8_t, 8> approval{'G','M','A','L',0,1,0,0};
    const bool approval_header = message.size() == 156 && std::equal(approval.begin(), approval.end(), message.begin());
    require(approval_header == (role_ == SigningRole::authority), "Signing key role mismatch");
    const ErrorScope errors;
    Digest ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    Signature out{};
    std::size_t n = out.size();
    require(ctx && EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, key_.get()) == 1 &&
            EVP_DigestSign(ctx.get(), out.data(), &n, message.data(), message.size()) == 1 && n == out.size(),
            "Ed25519 signing failed");
    return out;
}

bool verify(const Key &pub, std::span<const std::uint8_t> message, const Signature &signature) {
    if (std::all_of(pub.begin() + 1, pub.end(), [](auto b) { return !b; }) && pub[0] <= 1)
        return false;
    const ErrorScope errors;
    Pkey key(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, pub.data(), pub.size()), EVP_PKEY_free);
    Digest ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    require(key && ctx && EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) == 1,
            "Ed25519 verification unavailable");
    const int result = EVP_DigestVerify(ctx.get(), signature.data(), signature.size(), message.data(), message.size());
    require(result >= 0, "Ed25519 verification failed");
    return result == 1;
}
} // namespace glyphometry::tyq
