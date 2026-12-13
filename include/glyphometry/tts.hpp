#pragma once

#include <glyphometry/approval.hpp>

namespace glyphometry::tts {

using Bytes = tyq::Bytes;
using View = std::span<const std::uint8_t>;
inline constexpr std::size_t max_envelope_bytes = tyq::max_publication_bytes + 160;

// Keep the local record separate from the public ttsr1 recipient address.
struct LocalRecipient {
    std::string encrypted;
    std::string address;
};
[[nodiscard]] LocalRecipient generate_recipient(std::string_view password);
// Unlock once for a batch. The password can be discarded immediately.
class RecipientKey {
public:
    RecipientKey(std::string_view encrypted, std::string_view password);
    ~RecipientKey();
    RecipientKey(const RecipientKey &) = delete;
    RecipientKey &operator=(const RecipientKey &) = delete;
    [[nodiscard]] std::string address() const;
private:
    friend class VerifiedDelivery;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The receipt pins one font and one randomized delivery. It never supplies
// the publisher key. Keep the expected receipt to reject older deliveries.
struct Receipt {
    std::string font_sha256;
    std::string delivery_sha256;
    [[nodiscard]] std::string text() const;
    [[nodiscard]] static Receipt parse(std::string_view);
};

struct Delivery {
    Bytes bytes;
    Receipt receipt;
};

// Each call uses a fresh HPKE sender context. The signing callback receives
// only the encrypted transcript and the font digest.
[[nodiscard]] Delivery seal(View font, std::string_view recipient, const tyq::PublicKey &publisher,
                            const tyq::Signer &sign, std::stop_token stop = {});

// Public authentication succeeds before a recipient password is requested.
// Only open() checks the recipient, decrypted source digest and font profile.
class VerifiedDelivery {
public:
    [[nodiscard]] static VerifiedDelivery verify(View envelope, const tyq::PublicKey &trusted_publisher,
                                                  const Receipt &expected);
    [[nodiscard]] const tyq::PublicKey &publisher() const noexcept { return publisher_; }
    [[nodiscard]] const Receipt &receipt() const noexcept { return receipt_; }
    // The caller owns the returned plaintext and determines its lifetime.
    [[nodiscard]] Bytes open(const RecipientKey &, std::stop_token stop = {}) const;
    // No plaintext leaves this call unless both the delivery and exact
    // approved copy authenticate. A detached claim must be supplied separately.
    [[nodiscard]] Bytes open_approved(const RecipientKey &, const approval::Permit &, View detached = {},
                                      std::stop_token stop = {}) const;
private:
    VerifiedDelivery(Bytes authenticated, tyq::PublicKey publisher, Receipt receipt);
    Bytes authenticated_;
    tyq::PublicKey publisher_;
    Receipt receipt_;
};
} // namespace glyphometry::tts
