#pragma once

#include <glyphometry/design.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry::tyq {

inline constexpr std::size_t max_font_bytes = 16u * 1024u * 1024u;
inline constexpr std::size_t max_publication_bytes = 88 + 64 * 20 + max_font_bytes + 64;

using PublicKey = std::array<std::uint8_t, 32>;
using Bytes = std::vector<std::uint8_t>;
using Signer = std::function<std::array<std::uint8_t, 64>(std::span<const std::uint8_t>)>;

class VerifiedFont;
[[nodiscard]] std::string address(const PublicKey &);
[[nodiscard]] PublicKey parse_address(std::string_view);

struct PairRule {
    std::uint32_t left{}, right{}; // Unicode scalars
    std::uint16_t minimum_gap{};   // design units
    std::array<std::int16_t, 4> controls{}; // absolute cubic Bernstein adjustments
};

struct Program {
    std::uint16_t first_ppem{}, last_ppem{};
    std::vector<PairRule> pairs;
};

struct PairBound {
    int least{}, greatest{};       // rounded extrema over continuous sizes, including between grid points
    Rational clearance_lower{};    // decoded outlines, all sizes in the closed domain
};

struct Instance {
    Bytes ttf;
    std::vector<KerningPair> pairs;
};

// The signing callback sees the complete domain-separated message, once,
// only after the program and encoded font pass the geometric checks.
[[nodiscard]] Bytes publish(const FontDesign &, Program, const PublicKey &, const Signer &,
                            const VerifiedFont *parent = nullptr, std::stop_token stop = {});

// An authenticated, immutable snapshot. Trust must come from outside the file.
// The optional digest pins one exact release by lowercase SHA-256.
class VerifiedFont {
public:
    [[nodiscard]] static VerifiedFont open(std::span<const std::uint8_t>, const PublicKey &trusted,
                                           std::string_view digest = {}, std::stop_token stop = {});
    [[nodiscard]] bool release_pinned() const;
    [[nodiscard]] const Program &program() const;
    [[nodiscard]] const std::vector<PairBound> &bounds() const;
    [[nodiscard]] const std::string &sha256() const;
    [[nodiscard]] const PublicKey &signer() const;
    // Empty only for a root publication. Opening one file does not verify its history.
    [[nodiscard]] const std::string &parent_sha256() const;
    [[nodiscard]] bool follows(const VerifiedFont &previous) const;
    // Size in 1/64 pixels per em. Out-of-domain requests fail.
    [[nodiscard]] Instance render(std::uint32_t ppem64) const;
private:
    struct Data;
    explicit VerifiedFont(std::shared_ptr<const Data> data);
    std::shared_ptr<const Data> data_;
};

} // namespace glyphometry::tyq
