#pragma once

#include <glyphometry/ownership.hpp>
#include <set>

namespace glyphometry::approval {
using ownership::View;
using Digest = std::array<std::uint8_t, 32>;
inline constexpr std::size_t max_entries = 65536;
inline constexpr std::size_t header_size = 220;
inline constexpr std::size_t max_list_bytes = header_size + max_entries * 32;
inline constexpr std::size_t max_proof_bytes = header_size + 4 + 16 * 32;
[[nodiscard]] std::string authority_address(const tyq::PublicKey &);
[[nodiscard]] tyq::PublicKey parse_authority(std::string_view);

struct Publication {
    tyq::Bytes list;
    std::string checkpoint;
};

struct Evidence {
    tyq::Bytes proof;
    std::string ticket;
};

// Sign a complete replacement set of verified GMOW copies. Retain only
// their commitments. A successor omitting a copy withdraws its approval.
class Batch {
public:
    explicit Batch(tyq::PublicKey publisher) : publisher_(publisher) {}
    void add(View font, View detached = {});
    [[nodiscard]] Publication publish(const tyq::PublicKey &authority, const tyq::Signer &,
                                      std::string_view previous = {}, std::uint64_t expires = 0) const;
private:
    tyq::PublicKey publisher_;
    std::set<Digest> leaves_;
};

// First trust requires both keys from outside the list. Persist the
// current checkpoint independently, replacing it only with advance().
[[nodiscard]] std::string start(View list, const tyq::PublicKey &publisher, const tyq::PublicKey &authority);
[[nodiscard]] std::string advance(View list, std::string_view previous);
// Replay stored, consecutive signed headers from a separately pinned genesis.
// Historical entries may have expired. A live proof always checks its own expiry.
// With an external minimum, require that exact checkpoint in the chain.
[[nodiscard]] std::string replay(std::string_view genesis, View subsequent_headers,
                                 std::string_view minimum = {});
[[nodiscard]] Evidence prove(View list, std::string_view checkpoint, View font, View detached = {});

enum class Validity { until_replaced, require_expiry };

// The checkpoint selects the current release. The separately trusted
// ticket selects a single copy even when several copies share a release.
// open authenticates membership. verify authenticates the actual font.
class Permit {
public:
    [[nodiscard]] static Permit open(std::string_view checkpoint, std::string_view ticket, View proof,
                                     Validity policy = Validity::until_replaced);
    [[nodiscard]] ownership::Claim verify(View font, View detached = {}) const;
    void check_time() const;
    [[nodiscard]] const tyq::PublicKey &publisher() const noexcept { return publisher_; }
    [[nodiscard]] const tyq::PublicKey &authority() const noexcept { return authority_; }
    [[nodiscard]] std::uint64_t edition() const noexcept { return edition_; }
    [[nodiscard]] std::uint64_t expires() const noexcept { return expires_; }
private:
    Permit() = default;
    tyq::PublicKey publisher_, authority_;
    Digest leaf_;
    std::uint64_t edition_{}, expires_{};
};
} // namespace glyphometry::approval
