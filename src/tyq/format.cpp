#include <glyphometry/tyq.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#include "crypto.hpp"
#include "curve.hpp"
#include "pair_positioning.hpp"
#include "patch.hpp"
#include "profile.hpp"
#include "../geometry/horizontal_distance.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <stdexcept>
#include <utility>

namespace glyphometry::tyq {
namespace {
using View = std::span<const std::uint8_t>;
constexpr std::array<std::uint8_t, 8> magic{'T','Y','Q','F','N','T',13,10};
constexpr std::size_t header_size = 88, record_size = 20, signature_size = 64;
constexpr std::size_t max_rules = 64;
static_assert(max_publication_bytes == header_size + max_rules * record_size + max_font_bytes + signature_size);
constexpr unsigned cubic_pair = 1;
constexpr std::string_view hex = "0123456789abcdef";

void require(bool ok, const char *message) {
    if (!ok)
        throw std::invalid_argument(message);
}

void running(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("TYQ operation cancelled");
}

void put16(Bytes &bytes, unsigned n) {
    bytes.push_back(static_cast<std::uint8_t>(n >> 8));
    bytes.push_back(static_cast<std::uint8_t>(n));
}
void put32(Bytes &bytes, std::uint32_t n) {
    put16(bytes, n >> 16);
    put16(bytes, n);
}

// Header and record lengths are checked before reading their respective fields.
std::uint16_t u16(View v, std::size_t at) {
    return static_cast<std::uint16_t>((v[at] << 8) | v[at + 1]);
}
std::uint32_t u32(View v, std::size_t at) {
    return (std::uint32_t{u16(v, at)} << 16) | u16(v, at + 2);
}

auto key(const PairRule &p) { return std::pair{p.left, p.right}; }

void validate(const Program &p) {
    require(p.first_ppem && p.first_ppem < p.last_ppem && p.last_ppem <= 4096,
            "Expected increasing ppem endpoints in 1..4096");
    require(!p.pairs.empty() && p.pairs.size() <= max_rules, "Expected 1 to 64 pair instructions");
    const auto scalar = [](std::uint32_t cp) {
        return cp >= 32 && cp <= 0x10ffff && (cp < 0xd800 || cp > 0xdfff);
    };
    for (std::size_t i = 0; i < p.pairs.size(); ++i) {
        const auto &r = p.pairs[i];
        require(scalar(r.left) && scalar(r.right), "Invalid character in pair program");
        require(!i || key(p.pairs[i-1]) < key(r), "Duplicate or unordered pair instruction");
    }
}

struct Checked {
    Program program;
    PairTemplate layout;
    std::vector<PairBound> bounds;
    std::vector<std::size_t> offsets;

    Checked(Program p, Bytes bytes, std::stop_token stop)
        : program(std::move(p)), layout(std::move(bytes)), offsets(program.pairs.size()) {
        running(stop);
        auto face = FontFace::borrow(layout.bytes());
        validate_profile(face, stop);
        const Font font{std::move(face)};
        // A synthetic alphabet lets the GPOS writer use decoded GIDs directly.
        std::vector<detail::GridLetter> alphabet(font.glyph_count() - 1);
        std::vector<KerningPair> ids;
        ids.reserve(program.pairs.size());
        for (unsigned i = 0; i < alphabet.size(); ++i)
            alphabet[i].scalar = i + 1;
        const auto gid = [&](std::uint32_t cp) {
            const auto id = font.glyph_id(cp);
            require(id && *id && *id < font.glyph_count(), "Unmapped character in pair program");
            return *id;
        };
        for (const auto &r : program.pairs)
            ids.push_back({gid(r.left), gid(r.right), r.controls.front()});
        layout.expect_pairs(detail::pair_positioning(alphabet, ids, offsets));
        bounds.reserve(ids.size());

        std::map<unsigned, Outline> cache;
        std::size_t budget = 4096;
        const auto outline = [&](unsigned id) -> const Outline & {
            auto [it, fresh] = cache.try_emplace(id);
            if (fresh) {
                it->second = font.outline(id);
                std::size_t count = 0;
                for (const auto &path : it->second.contours)
                    count += path.size();
                require(count && count <= 256 && count <= budget, "Empty or excessive pair geometry");
                budget -= count;
            }
            return it->second;
        };
        for (std::size_t i = 0; i < ids.size(); ++i) {
            running(stop);
            const auto &r = program.pairs[i];
            const auto &pair = ids[i];
            const auto &left = outline(pair.left);
            const auto &right = outline(pair.right);
            const auto distance = detail::horizontal_distance(left, right, Rational(1, 64), stop);
            running(stop);
            require(distance.has_value(), "No certified shared height for pair");
            const auto range = rounded_range(r.controls);
            const int advance = static_cast<int>(font.default_advance(pair.left));
            require(advance + range.minimum > 0, "Program may reverse or stop the advance");
            Rational lower = distance->lower + advance + range.minimum;
            if (lower < r.minimum_gap)
                throw std::invalid_argument("Cannot certify minimum gap for pair " +
                    std::to_string(r.left) + "/" + std::to_string(r.right) + " (lower bound " + lower.str() + ")");
            bounds.push_back({range.minimum, range.maximum, std::move(lower)});
        }
    }
};
} // namespace

Bytes publish(const FontDesign &input, Program p, const PublicKey &pub, const Signer &signer,
              const VerifiedFont *parent, std::stop_token stop) {
    require(!parent || parent->signer() == pub, "A successor must use the same publisher key");
    running(stop);
    require(!p.pairs.empty() && p.pairs.size() <= max_rules, "Expected 1 to 64 pair instructions");
    std::sort(p.pairs.begin(), p.pairs.end(), [](const auto &a, const auto &b) { return key(a) < key(b); });
    validate(p);
    // Do not silently discard pairs when replacing the complete GPOS table.
    FontDesign design = input;
    std::map<std::pair<unsigned, unsigned>, int> initial;
    for (const auto &r : p.pairs)
        initial.emplace(key(r), r.controls[0]);
    for (const auto &pair : design.kerning) {
        const auto it = initial.find({pair.left, pair.right});
        require(it != initial.end() && it->second == pair.adjustment,
                "Every existing pair must match the first control");
        initial.erase(it);
    }
    for (const auto &[pair, adjustment] : initial)
        design.kerning.push_back({pair.first, pair.second, adjustment});
    const Checked checked(p, compile_design(design, stop).bytes, stop);
    const auto sfnt = checked.layout.bytes();
    Bytes out(magic.begin(), magic.end());
    out.reserve(header_size + record_size * p.pairs.size() + sfnt.size() + signature_size);
    put16(out, 1);
    put16(out, 0);
    put32(out, static_cast<std::uint32_t>(sfnt.size()));
    put16(out, p.first_ppem);
    put16(out, p.last_ppem);
    put16(out, static_cast<unsigned>(p.pairs.size()));
    put16(out, 0);
    out.insert(out.end(), pub.begin(), pub.end());
    if (parent) {
        const auto &hash = parent->sha256();
        for (std::size_t i = 0; i < hash.size(); i += 2)
            out.push_back(static_cast<std::uint8_t>(16 * hex.find(hash[i]) + hex.find(hash[i+1])));
    } else {
        out.resize(header_size, 0);
    }
    for (const auto &r : p.pairs) {
        put16(out, cubic_pair);
        put16(out, r.minimum_gap);
        put32(out, r.left);
        put32(out, r.right);
        for (auto n : r.controls)
            put16(out, static_cast<std::uint16_t>(n));
    }
    out.insert(out.end(), sfnt.begin(), sfnt.end());
    running(stop);
    const auto sig = signer(out);
    running(stop);
    require(verify(pub, out, sig), "Signer did not produce a valid Ed25519 signature");
    running(stop);
    out.insert(out.end(), sig.begin(), sig.end());
    return out;
}

struct VerifiedFont::Data {
    Checked checked;
    PublicKey pub;
    std::string digest, parent;
    bool pinned;
};

VerifiedFont::VerifiedFont(std::shared_ptr<const Data> data) : data_(std::move(data)) {}

VerifiedFont VerifiedFont::open(View bytes, const PublicKey &trusted, std::string_view digest, std::stop_token stop) {
    running(stop);
    require(digest.empty() || (digest.size() == 64 && digest.find_first_not_of(hex) == digest.npos),
            "Expected a lowercase SHA-256 release digest");
    require(bytes.size() >= header_size + signature_size &&
            bytes.size() <= max_publication_bytes, "Invalid capsule size");
    const auto message = bytes.first(bytes.size() - signature_size);
    Signature sig{};
    std::copy_n(bytes.last(signature_size).begin(), signature_size, sig.begin());
    require(std::equal(trusted.begin(), trusted.end(), message.begin() + 24), "Signer does not match trusted key");
    require(verify(trusted, message, sig), "Invalid TYQ signature");
    auto hash = detail::sha256(bytes);
    require(digest.empty() || hash == digest, "Release digest mismatch");
    require(std::equal(magic.begin(), magic.end(), message.begin()) && u16(message, 8) == 1 &&
            !u16(message, 10) && !u16(message, 22), "Unsupported TYQ header");
    const auto count = u16(message, 20);
    const auto size = u32(message, 12);
    const auto offset = header_size + count * record_size;
    require(count && count <= max_rules && size && size <= max_font_bytes && offset + size == message.size(),
            "Inconsistent TYQ lengths");
    Program p{u16(message, 16), u16(message, 18), {}};
    for (std::size_t i = header_size; i < offset; i += record_size) {
        require(u16(message, i) == cubic_pair, "Unknown TYQ instruction");
        PairRule r{u32(message, i + 4), u32(message, i + 8), u16(message, i + 2), {}};
        for (unsigned j = 0; j < 4; ++j)
            r.controls[j] = std::bit_cast<std::int16_t>(u16(message, i + 12 + j * 2));
        p.pairs.push_back(r);
    }
    validate(p);
    std::string parent;
    const auto predecessor = message.subspan(56, 32);
    if (std::any_of(predecessor.begin(), predecessor.end(), [](auto b) { return b != 0; })) {
        for (const auto byte : predecessor) {
            parent.push_back(hex[byte >> 4]);
            parent.push_back(hex[byte & 15]);
        }
    }
    Bytes sfnt(message.begin() + offset, message.end());
    auto result = std::make_shared<Data>(Data{
        Checked(std::move(p), std::move(sfnt), stop), trusted, std::move(hash), std::move(parent), !digest.empty()});
    running(stop);
    return VerifiedFont(std::move(result));
}

bool VerifiedFont::release_pinned() const { return data_->pinned; }
const Program &VerifiedFont::program() const { return data_->checked.program; }
const std::vector<PairBound> &VerifiedFont::bounds() const { return data_->checked.bounds; }
const std::string &VerifiedFont::sha256() const { return data_->digest; }
const PublicKey &VerifiedFont::signer() const { return data_->pub; }

const std::string &VerifiedFont::parent_sha256() const { return data_->parent; }
bool VerifiedFont::follows(const VerifiedFont &previous) const {
    return signer() == previous.signer() && parent_sha256() == previous.sha256();
}

Instance VerifiedFont::render(std::uint32_t ppem64) const {
    const auto &d = data_->checked;
    const auto first = program().first_ppem * 64u, last = program().last_ppem * 64u;
    require(ppem64 >= first && ppem64 <= last, "Requested size is outside the signed domain");
    Instance out;
    const auto baseline = d.layout.pairs();
    Bytes table(baseline.begin(), baseline.end());
    out.pairs.reserve(d.offsets.size());
    for (std::size_t i = 0; i < d.offsets.size(); ++i) {
        const auto &r = d.program.pairs[i];
        const int adjustment = evaluate(r.controls, ppem64 - first, last - first);
        const auto bits = static_cast<std::uint16_t>(adjustment);
        const auto pos = d.offsets[i];
        table[pos] = static_cast<std::uint8_t>(bits >> 8);
        table[pos + 1] = static_cast<std::uint8_t>(bits);
        out.pairs.push_back({r.left, r.right, adjustment});
    }
    out.ttf = d.layout.replace(table);
    return out;
}
} // namespace glyphometry::tyq
