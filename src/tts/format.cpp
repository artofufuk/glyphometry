#include <glyphometry/tts.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/ownership.hpp>
#include "address.hpp"
#include "crypto.hpp"
#include "sha256.hpp"

#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/hpke.h>
#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <utility>

namespace glyphometry::tts {
namespace {
constexpr std::array<std::uint8_t, 12> prefix{'T','T','S','F','N','T',13,10, 0,1, 0,1};
constexpr std::size_t metadata = 48, enc_size = 32, header = metadata + enc_size;
constexpr std::size_t tag = 16, signature_size = 64, overhead = header + tag + signature_size;
static_assert(tyq::max_publication_bytes + overhead == max_envelope_bytes);
constexpr OSSL_HPKE_SUITE suite{OSSL_HPKE_KEM_ID_X25519, OSSL_HPKE_KDF_ID_HKDF_SHA256,
                                OSSL_HPKE_AEAD_ID_AES_GCM_256};
constexpr std::string_view hex = "0123456789abcdef";
using Context = std::unique_ptr<OSSL_HPKE_CTX, decltype(&OSSL_HPKE_CTX_free)>;

void require(bool ok, const char *message) {
    if (!ok)
        throw std::invalid_argument(message);
}

void check_running(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("TTS operation cancelled");
}

void check_digest(std::string_view digest) {
    require(digest.size() == 64 && digest.find_first_not_of(hex) == digest.npos,
            "Expected a lowercase SHA-256 digest");
}

// Restrict the wire format to the unique little-endian encoding of a
// Montgomery u-coordinate. The HPKE provider checks the shared secret.
void check_coordinate(View u) {
    constexpr auto prime = [] {
        std::array<std::uint8_t, 32> p{};
        p.fill(0xff);
        p.front() = 0xed;
        p.back() = 0x7f;
        return p;
    }();
    require(u.size() == prime.size() &&
            std::lexicographical_compare(u.rbegin(), u.rend(), prime.rbegin(), prime.rend()) &&
            std::any_of(u.begin(), u.end(), [](auto b) { return b != 0; }),
            "Invalid X25519 coordinate");
}

void check_source(View bytes, const tyq::PublicKey &publisher, std::stop_token stop) {
    check_running(stop);
    require(bytes.size() >= 12 && bytes.size() <= tyq::max_publication_bytes, "Invalid source length");
    if (std::equal(bytes.begin(), bytes.begin() + 4, "TYQF")) {
        (void)tyq::VerifiedFont::open(bytes, publisher, {}, stop);
        return;
    }
    const bool ttf = bytes[0] == 0 && bytes[1] == 1 && bytes[2] == 0 && bytes[3] == 0;
    const bool otf = std::equal(bytes.begin(), bytes.begin() + 4, "OTTO");
    require((ttf || otf) && bytes.size() <= tyq::max_font_bytes, "Expected a standalone TTF, OTF or signed TYQ");
    const auto face = FontFace::borrow(bytes);
    if (face.table("GMOW"))
        (void)ownership::verify_embedded(bytes, publisher);
    require(face.face_count() == 1 && face.glyph_count() && face.units_per_em() &&
            (ttf ? face.table("glyf") && face.table("loca") : face.table("CFF ") || face.table("CFF2")),
            "Expected one outline font");
    (void)face.coverage();
}

// Bind the session to the immutable metadata and the out-of-band source
// digest. The transfer itself carries neither the digest nor the recipient.
auto context_info(View envelope, std::string_view digest) {
    std::array<unsigned char, metadata + 64> info{};
    std::copy_n(envelope.begin(), metadata, info.begin());
    std::copy(digest.begin(), digest.end(), info.begin() + metadata);
    return info;
}

struct ErrorScope {
    ErrorScope() { ERR_set_mark(); }
    ErrorScope(const ErrorScope &) = delete;
    ErrorScope &operator=(const ErrorScope &) = delete;
    ~ErrorScope() { ERR_pop_to_mark(); }
};

Context context(int role) {
    Context ctx(OSSL_HPKE_CTX_new(OSSL_HPKE_MODE_BASE, suite, role, nullptr, nullptr), OSSL_HPKE_CTX_free);
    if (!ctx || OSSL_HPKE_get_public_encap_size(suite) != enc_size)
        throw std::runtime_error("TTS v1 HPKE suite unavailable");
    return ctx;
}

void encrypt(Bytes &out, View source, const tyq::Key &recipient, std::string_view digest) {
    const ErrorScope errors;
    const auto ctx = context(OSSL_HPKE_ROLE_SENDER);
    const auto info = context_info(out, digest);
    std::size_t n = enc_size;
    require(OSSL_HPKE_encap(ctx.get(), out.data() + metadata, &n, recipient.data(), recipient.size(),
                            info.data(), info.size()) == 1 && n == enc_size,
            "Cannot encapsulate for this recipient");
    n = source.size() + tag;
    if (OSSL_HPKE_get_ciphertext_size(suite, source.size()) != n ||
        OSSL_HPKE_seal(ctx.get(), out.data() + header, &n, out.data(), header, source.data(), source.size()) != 1 ||
        n != source.size() + tag)
        throw std::runtime_error("TTS encryption failed");
}

void decrypt(View message, EVP_PKEY *key, std::string_view digest, Bytes &out) {
    const ErrorScope errors;
    const auto ctx = context(OSSL_HPKE_ROLE_RECEIVER);
    const auto info = context_info(message, digest);
    const auto ciphertext = message.subspan(header);
    std::size_t n = out.size();
    require(OSSL_HPKE_decap(ctx.get(), message.data() + metadata, enc_size, key, info.data(), info.size()) == 1 &&
            OSSL_HPKE_open(ctx.get(), out.data(), &n, message.data(), header,
                           ciphertext.data(), ciphertext.size()) == 1 && n == out.size(),
            "Cannot authenticate this delivery for the selected recipient");
}
} // namespace

LocalRecipient generate_recipient(std::string_view password) {
    auto record = tyq::generate_receiver(password);
    return {std::move(record.encrypted), tyq::encode_address("ttsr", record.public_key)};
}

struct RecipientKey::Impl {
    tyq::Pkey key;
};

RecipientKey::RecipientKey(std::string_view encrypted, std::string_view password)
    : impl_(std::make_unique<Impl>(Impl{tyq::unlock_receiver(encrypted, password)})) {}

RecipientKey::~RecipientKey() = default;

std::string RecipientKey::address() const {
    return tyq::encode_address("ttsr", tyq::extract(impl_->key.get()));
}

std::string Receipt::text() const {
    check_digest(font_sha256);
    check_digest(delivery_sha256);
    return "tts1@" + font_sha256 + "@" + delivery_sha256;
}

Receipt Receipt::parse(std::string_view s) {
    require(s.size() == 134 && s.starts_with("tts1@") && s[69] == '@',
            "Expected tts1@font-sha256@delivery-sha256");
    check_digest(s.substr(5, 64));
    check_digest(s.substr(70));
    return {std::string(s.substr(5, 64)), std::string(s.substr(70))};
}

Delivery seal(View font, std::string_view recipient, const tyq::PublicKey &publisher,
              const tyq::Signer &sign, std::stop_token stop) {
    const auto receiver = tyq::decode_address("ttsr", recipient);
    check_coordinate(receiver);
    require(static_cast<bool>(sign), "Missing publisher signer");
    check_source(font, publisher, stop);
    const auto digest = detail::sha256(font);
    Bytes out(font.size() + overhead);
    std::copy(prefix.begin(), prefix.end(), out.begin());
    for (unsigned i = 0; i < 4; ++i)
        out[12 + i] = static_cast<std::uint8_t>(font.size() >> (24 - 8 * i));
    std::copy(publisher.begin(), publisher.end(), out.begin() + 16);
    check_running(stop);
    encrypt(out, font, receiver, digest);
    // The detached digest and Ed25519 signature occupy the same number
    // of bytes. Reuse the tail instead of copying a second font-sized buffer.
    std::copy(digest.begin(), digest.end(), out.end() - signature_size);
    check_running(stop);
    const auto sig = sign(out);
    check_running(stop);
    require(tyq::verify(publisher, out, sig), "Invalid TTS publisher signature");
    std::copy(sig.begin(), sig.end(), out.end() - signature_size);
    Receipt receipt{digest, detail::sha256(out)};
    return {std::move(out), std::move(receipt)};
}

VerifiedDelivery::VerifiedDelivery(Bytes authenticated, tyq::PublicKey publisher, Receipt receipt)
    : authenticated_(std::move(authenticated)), publisher_(publisher), receipt_(std::move(receipt)) {}

VerifiedDelivery VerifiedDelivery::verify(View envelope, const tyq::PublicKey &trusted_publisher,
                                          const Receipt &expected) {
    check_digest(expected.font_sha256);
    check_digest(expected.delivery_sha256);
    require(envelope.size() >= overhead + 12 && envelope.size() <= max_envelope_bytes, "Invalid TTS length");
    require(std::equal(prefix.begin(), prefix.end(), envelope.begin()), "Unsupported TTS header");
    std::uint32_t size = 0;
    for (unsigned i = 12; i < 16; ++i)
        size = (size << 8) | envelope[i];
    require(size == envelope.size() - overhead, "Inconsistent TTS source length");
    require(std::equal(trusted_publisher.begin(), trusted_publisher.end(), envelope.begin() + 16),
            "Unexpected TTS publisher");
    check_coordinate(envelope.subspan(metadata, enc_size));
    Bytes message(envelope.begin(), envelope.end());
    require(detail::sha256(message) == expected.delivery_sha256, "Delivery digest mismatch");
    tyq::Signature sig{};
    std::copy_n(message.end() - signature_size, signature_size, sig.begin());
    std::copy(expected.font_sha256.begin(), expected.font_sha256.end(), message.end() - signature_size);
    require(tyq::verify(trusted_publisher, message, sig), "Invalid signed receipt");
    message.resize(message.size() - signature_size);
    return VerifiedDelivery(std::move(message), trusted_publisher, expected);
}

Bytes VerifiedDelivery::open(const RecipientKey &recipient, std::stop_token stop) const {
    check_running(stop);
    require(authenticated_.size() >= header + tag + 12, "Missing verified delivery");
    Bytes font(authenticated_.size() - header - tag);
    try {
        decrypt(authenticated_, recipient.impl_->key.get(), receipt_.font_sha256, font);
        require(detail::sha256(font) == receipt_.font_sha256, "Source digest mismatch");
        check_source(font, publisher_, stop);
        check_running(stop);
    } catch (...) {
        OPENSSL_cleanse(font.data(), font.size());
        throw;
    }
    return font;
}

Bytes VerifiedDelivery::open_approved(const RecipientKey &recipient, const approval::Permit &permit,
                                      View detached, std::stop_token stop) const {
    require(permit.publisher() == publisher_, "Delivery differs from approved publisher");
    permit.check_time();
    auto font = open(recipient, stop);
    try {
        (void)permit.verify(font, detached);
        check_running(stop);
    } catch (...) {
        OPENSSL_cleanse(font.data(), font.size());
        throw;
    }
    return font;
}
} // namespace glyphometry::tts
