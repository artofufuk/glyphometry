#include "bridge.hpp"
#include "input.hpp"
#include "proof.hpp"
#include "sha256.hpp"

namespace glyphometry::mcp {
j::object verify_owner(ownership::View font, std::string_view trust, ownership::View detached) {
    check(trust.size() == 62 || (trust.size() == 127 && trust[62] == '@'),
          "Supply a trusted tyq1 address optionally followed by @ and the font SHA-256");
    const auto key = tyq::parse_address(trust.substr(0, 62));
    const auto hash = detail::sha256(font);
    const bool pinned = trust.size() != 62;
    check(!pinned || trust.substr(63) == hash, "Font differs from pinned digest");
    const auto claim = detached.empty() ? ownership::verify_embedded(font, key) :
                                          ownership::verify(font, detached, key);
    return {{"format", "gmow/1"}, {"publisher", tyq::address(key)}, {"owner", claim.owner},
            {"copyId", claim.copy_id}, {"sourceSha256", claim.source_sha256}, {"fontSha256", hash},
            {"recordSha256", detail::sha256(detached.empty() ? font.last(ownership::record_size) : detached)},
            {"embedded", detached.empty()}, {"fontPinned", pinned}, {"signatureVerified", true}};
}

ProofOnly::ProofOnly(const std::filesystem::path &path, std::string_view trust, std::string_view text) {
    const auto data = tyq::read_bytes(path, tyq::max_font_bytes);
    claim_ = verify_owner(bytes_of(data), trust);
    check(text.size() <= 96, "Proof exceeds 96 UTF-8 bytes");
    const auto codes = scalars(j::value(std::string(text)));
    check(!codes.empty() && codes.size() <= 24, "Choose 1 to 24 proof characters");
    const Font font(bytes_of(data));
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

j::array ProofOnly::tools() {
    const j::object flags{{"readOnlyHint", true}, {"openWorldHint", false}, {"destructiveHint", false}};
    const j::object schema{{"type", "object"}, {"properties", j::object{}}, {"additionalProperties", false}};
    return {j::object{{"name", "font_owner"}, {"description", "Read the publisher's verified public assertion and copy ID."},
                      {"inputSchema", schema}, {"annotations", flags}},
            j::object{{"name", "preview_owner"}, {"description", "Get the fixed nominal 48 ppem PNG chosen by the operator."},
                      {"inputSchema", schema}, {"annotations", flags}}};
}

Report ProofOnly::call(std::string_view name, const j::object &args) const {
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
