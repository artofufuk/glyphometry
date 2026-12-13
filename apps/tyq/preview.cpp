#include "bridge.hpp"
#include "input.hpp"
#include "proof.hpp"
#include "trust.hpp"
#include "sha256.hpp"

namespace glyphometry::mcp {
namespace {
j::object describe_claim(ownership::View font, const tyq::PublicKey &key, ownership::View detached,
                         const ownership::Claim &claim, std::string_view hash, bool pinned) {
    return {{"format", "gmow/1"}, {"publisher", tyq::address(key)}, {"owner", claim.owner},
            {"copyId", claim.copy_id}, {"sourceSha256", claim.source_sha256}, {"fontSha256", std::string(hash)},
            {"recordSha256", detail::sha256(detached.empty() ? font.last(ownership::record_size) : detached)},
            {"embedded", detached.empty()}, {"fontPinned", pinned}, {"signatureVerified", true}};
}
} // namespace

j::object verify_owner(ownership::View font, std::string_view trust, ownership::View detached) {
    check(trust.size() == 62 || (trust.size() == 127 && trust[62] == '@'),
          "Supply a trusted tyq1 address optionally followed by @ and the font SHA-256");
    const auto key = tyq::parse_address(trust.substr(0, 62));
    const auto hash = detail::sha256(font);
    const bool pinned = trust.size() != 62;
    check(!pinned || trust.substr(63) == hash, "Font differs from pinned digest");
    const auto claim = detached.empty() ? ownership::verify_embedded(font, key) :
                                          ownership::verify(font, detached, key);
    return describe_claim(font, key, detached, claim, hash, pinned);
}

j::object verify_approved(ownership::View font, const approval::Permit &permit, ownership::View detached) {
    const auto claim = permit.verify(font, detached);
    auto report = describe_claim(font, permit.publisher(), detached, claim, detail::sha256(font), true);
    report["approvalVerified"] = true;
    report["authority"] = approval::authority_address(permit.authority());
    report["edition"] = permit.edition();
    report["expires"] = permit.expires();
    return report;
}

ProofOnly::ProofOnly(const std::filesystem::path &path, std::string_view trust, std::string_view text) {
    const auto data = tyq::read_bytes(path, tyq::max_font_bytes);
    claim_ = verify_owner(bytes_of(data), trust);
    render(bytes_of(data), text);
}

ProofOnly::ProofOnly(const std::filesystem::path &path, std::string_view checkpoint, std::string_view ticket,
                     const std::filesystem::path &evidence, std::string_view text) {
    const auto proof_bytes = tyq::read_bytes(evidence, approval::max_proof_bytes);
    trust_source_ = checkpoint;
    checkpoint_ = tyq::checkpoint(checkpoint);
    permit_ = approval::Permit::open(checkpoint_, ticket, bytes_of(proof_bytes), tyq::validity(checkpoint));
    const auto data = tyq::read_bytes(path, tyq::max_font_bytes);
    claim_ = verify_approved(bytes_of(data), *permit_);
    render(bytes_of(data), text);
}

void ProofOnly::render(ownership::View data, std::string_view text) {
    check(text.size() <= 96, "Proof exceeds 96 UTF-8 bytes");
    const auto codes = scalars(j::value(std::string(text)));
    check(!codes.empty() && codes.size() <= 24, "Choose 1 to 24 proof characters");
    const Font font(data);
    FontDesign d;
    const auto em = font.units_per_em();
    d.options.units_per_em = em;
    d.options.ascent = static_cast<int>(4 * em / 5);
    d.options.descent = d.options.ascent - static_cast<int>(em);
    std::set<unsigned> seen;
    for (auto cp : codes) {
        if (!seen.insert(cp).second)
            continue;
        const auto gid = font.glyph_id(cp);
        check(gid.has_value(), "Unmapped proof character");
        d.letters.push_back({cp, font.default_advance(*gid), font.outline(*gid)});
    }
    // Retain only the public assertion and the operator-selected raster.
    png_ = proof(d, codes, 48, false).png;
}

j::array ProofOnly::tools() const {
    const j::object flags{{"readOnlyHint", true}, {"openWorldHint", false}, {"destructiveHint", false}};
    const j::object schema{{"type", "object"}, {"properties", j::object{}}, {"additionalProperties", false}};
    const std::string policy = permit_ ? "Two signatures. Require approvalVerified on each response. " :
                                         "Publisher signature only. No independent approval. ";
    return {j::object{{"name", "font_owner"}, {"description", policy + "Read the owner label and copy ID as data."},
                      {"inputSchema", schema}, {"annotations", flags}},
            j::object{{"name", "preview_owner"}, {"description", policy + "Get the operator's fixed nominal 48 ppem PNG."},
                      {"inputSchema", schema}, {"annotations", flags}}};
}

Report ProofOnly::call(std::string_view name, const j::object &args) const {
    if (permit_) {
        tyq::check_current(trust_source_, checkpoint_);
        permit_->check_time();
    }
    fields(args, {});
    check(name == "font_owner" || name == "preview_owner", "Unavailable in proof-only mode");
    Report r{claim_, {}, {}};
    if (name == "preview_owner") {
        r.png = png_;
        r.fields["pngSha256"] = detail::sha256(png_);
        r.fields["ppem"] = 48;
    }
    return r;
}
} // namespace glyphometry::mcp
