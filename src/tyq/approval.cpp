#include <glyphometry/approval.hpp>
#include "crypto.hpp"
#include "address.hpp"
#include <openssl/evp.h>
#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <limits>
#include <stdexcept>

namespace glyphometry::approval {
namespace {
using tyq::Bytes;
using tyq::PublicKey;
using Leaves = std::span<const Digest>;
constexpr std::array<std::uint8_t, 8> magic{'G','M','A','L',0,1,0,0};
constexpr std::size_t signed_size = header_size - 64;
constexpr std::string_view alphabet = "0123456789abcdef";

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::invalid_argument(reason);
}

Digest hash(View bytes) {
    Digest result{};
    std::size_t size = 0;
    if (EVP_Q_digest(nullptr, "SHA256", nullptr, bytes.data(), bytes.size(), result.data(), &size) != 1 ||
        size != result.size())
        throw std::runtime_error("SHA-256 unavailable");
    return result;
}

std::string hex(const Digest &d) {
    std::string text;
    text.reserve(64);
    for (auto b : d) {
        text += alphabet[b >> 4];
        text += alphabet[b & 15];
    }
    return text;
}

Digest parse_hex(std::string_view text) {
    require(text.size() == 64 && text.find_first_not_of(alphabet) == text.npos, "Invalid approval digest");
    Digest out{};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>((alphabet.find(text[2*i]) << 4) | alphabet.find(text[2*i+1]));
    return out;
}

void append(Bytes &b, View values) { b.insert(b.end(), values.begin(), values.end()); }

void put(Bytes &b, std::uint64_t value, unsigned width) {
    while (width)
        b.push_back(static_cast<std::uint8_t>(value >> (8 * --width)));
}

std::uint64_t integer(View b, unsigned offset, unsigned width) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value = (value << 8) | b[offset+i];
    return value;
}

Digest read_digest(View b, std::size_t offset) {
    Digest result{};
    std::copy_n(b.begin()+offset, result.size(), result.begin());
    return result;
}

void valid_time(std::uint64_t expires) {
    if (!expires)
        return;
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    require(now >= 0 && static_cast<std::uint64_t>(now) < expires, "Approval expired or clock unavailable");
}

Digest commitment(View font, View detached) {
    require(font.size() >= ownership::record_size && font.size() <= tyq::max_font_bytes &&
            (detached.empty() || detached.size() == ownership::record_size), "Invalid approved copy size");
    Bytes data{0, 'G','M','O','W', 0,1, static_cast<std::uint8_t>(detached.empty() ? 1 : 2)};
    append(data, hash(font));
    append(data, hash(detached.empty() ? font.last(ownership::record_size) : detached));
    return hash(data);
}

ownership::Claim authenticate(View font, View detached, const PublicKey &key) {
    return detached.empty() ? ownership::verify_embedded(font, key) : ownership::verify(font, detached, key);
}

// RFC 9162 tree shape and distinct leaf/node prefixes. Odd tails are
// complete subtrees, never duplicates of the final leaf.
Digest join(const Digest &left, const Digest &right) {
    std::array<std::uint8_t, 65> node{1};
    std::copy(left.begin(), left.end(), node.begin()+1);
    std::copy(right.begin(), right.end(), node.begin()+33);
    return hash(node);
}

Digest tree(Leaves leaves) {
    if (leaves.empty())
        return hash({});
    if (leaves.size() == 1)
        return leaves.front();
    const auto split = std::bit_floor(leaves.size()-1);
    return join(tree(leaves.first(split)), tree(leaves.subspan(split)));
}

void path(Leaves leaves, std::size_t index, Bytes &out) {
    if (leaves.size() == 1)
        return;
    const auto split = std::bit_floor(leaves.size()-1);
    if (index < split) {
        path(leaves.first(split), index, out);
        append(out, tree(leaves.subspan(split)));
    } else {
        path(leaves.subspan(split), index-split, out);
        append(out, tree(leaves.first(split)));
    }
}

Digest reconstruct(std::size_t count, std::size_t index, const Digest &leaf, View &siblings) {
    if (count == 1)
        return leaf;
    const auto split = std::bit_floor(count-1);
    const bool left = index < split;
    const auto child = left ? reconstruct(split, index, leaf, siblings)
                            : reconstruct(count-split, index-split, leaf, siblings);
    require(siblings.size() >= 32, "Incomplete approval path");
    const auto sibling = read_digest(siblings, 0);
    siblings = siblings.subspan(32);
    return left ? join(child, sibling) : join(sibling, child);
}

struct Pin {
    PublicKey publisher, authority;
    std::uint64_t edition;
    Digest digest;

    std::string text() const {
        return "gma1@" + tyq::address(publisher) + "@" + authority_address(authority) +
               "@" + std::to_string(edition) + "@" + hex(digest);
    }
};

Pin parse(std::string_view s) {
    // Fixed-length tyq1 and gak1 addresses followed by canonical decimal and hex.
    require(s.size() >= 197 && s.size() <= 216 && s.starts_with("gma1@") &&
            s[67] == '@' && s[130] == '@' && s[s.size()-65] == '@', "Invalid approval checkpoint");
    const auto version = s.substr(131, s.size()-196);
    std::uint64_t number{};
    const auto end = version.data()+version.size();
    const auto result = std::from_chars(version.data(), end, number);
    require(result.ec == std::errc{} && result.ptr == end && number && version.front() != '0',
            "Invalid approval edition");
    Pin pin{tyq::parse_address(s.substr(5,62)), parse_authority(s.substr(68,62)), number, parse_hex(s.substr(s.size()-64))};
    require(pin.publisher != pin.authority, "Independent approval key required");
    return pin;
}

struct Header {
    Pin pin;
    std::uint64_t expires;
    std::size_t count;
    Digest parent, root;
};

Header header(View b, const PublicKey &publisher, const PublicKey &authority, bool historical = false) {
    require(b.size() >= header_size && std::equal(magic.begin(), magic.end(), b.begin()),
            "Missing or unsupported approval header");
    require(publisher != authority && read_digest(b, 8) == publisher && read_digest(b, 40) == authority,
            "Unexpected publisher or approval authority");
    tyq::Signature signature{};
    std::copy_n(b.begin()+signed_size, signature.size(), signature.begin());
    require(tyq::verify(authority, b.first(signed_size), signature), "Invalid approval signature");
    const auto edition = integer(b, 72, 8), expires = integer(b, 80, 8), n = integer(b, 88, 4);
    const auto parent = read_digest(b, 92);
    require(edition && n <= max_entries && (edition == 1) == (parent == Digest{}), "Invalid approval header");
    if (!historical)
        valid_time(expires);
    return {{publisher, authority, edition, hash(b.first(header_size))}, expires, static_cast<std::size_t>(n),
            parent, read_digest(b, 124)};
}

struct List {
    Header info;
    std::vector<Digest> entries;
};

List load(View list, const PublicKey &publisher, const PublicKey &authority) {
    const auto info = header(list, publisher, authority);
    require(list.size() == header_size + 32 * info.count, "Invalid approval list length");
    std::vector<Digest> entries;
    entries.reserve(info.count);
    for (std::size_t i = header_size; i < list.size(); i += 32) {
        const auto d = read_digest(list, i);
        require(entries.empty() || entries.back() < d, "Noncanonical approval set");
        entries.push_back(d);
    }
    require(tree(entries) == info.root, "Approval list disagrees with its signed root");
    return {info, std::move(entries)};
}

void current(const Header &h, const Pin &p) {
    require(h.pin.edition == p.edition && h.pin.digest == p.digest, "Stale or different approval checkpoint");
}

void successor(const Header &h, const Pin &p) {
    require(h.pin.edition > p.edition && h.pin.edition - p.edition == 1 && h.parent == p.digest,
            "Expected the direct successor of the current checkpoint");
}
} // namespace

std::string authority_address(const PublicKey &key) { return tyq::encode_address("gak", key); }
PublicKey parse_authority(std::string_view text) { return tyq::decode_address("gak", text); }

void Batch::add(View font, View detached) {
    require(leaves_.size() < max_entries, "Approval set full");
    (void)authenticate(font, detached, publisher_);
    require(leaves_.insert(commitment(font, detached)).second, "Duplicate approval entry");
}

Publication Batch::publish(const PublicKey &authority, const tyq::Signer &sign,
                           std::string_view previous, std::uint64_t expires) const {
    require(authority != publisher_ && sign, "Independent approval signer required");
    valid_time(expires);
    std::uint64_t edition = 1;
    Digest parent{};
    if (!previous.empty()) {
        const auto p = parse(previous);
        require(p.publisher == publisher_ && p.authority == authority &&
                p.edition < std::numeric_limits<std::uint64_t>::max(), "Invalid predecessor for approval");
        edition = p.edition + 1;
        parent = p.digest;
    }
    const std::vector<Digest> entries(leaves_.begin(), leaves_.end());
    Bytes list;
    list.reserve(header_size + entries.size() * 32);
    append(list, magic);
    append(list, publisher_);
    append(list, authority);
    put(list, edition, 8);
    put(list, expires, 8);
    put(list, entries.size(), 4);
    append(list, parent);
    append(list, tree(entries));
    const auto signature = sign(list);
    require(tyq::verify(authority, list, signature), "Approval signer does not match authority");
    append(list, signature);
    const auto checkpoint = Pin{publisher_, authority, edition, hash(list)}.text();
    for (const auto &d : entries)
        append(list, d);
    return {std::move(list), checkpoint};
}

std::string start(View list, const PublicKey &publisher, const PublicKey &authority) {
    const auto result = load(list, publisher, authority);
    require(result.info.pin.edition == 1, "Expected initial approval list");
    return result.info.pin.text();
}

std::string advance(View list, std::string_view previous) {
    const auto p = parse(previous);
    const auto result = load(list, p.publisher, p.authority);
    successor(result.info, p);
    return result.info.pin.text();
}

std::string replay(std::string_view genesis, View entries, std::string_view minimum) {
    auto p = parse(genesis);
    require(p.edition == 1 && entries.size() % header_size == 0, "Incomplete approval history");
    const auto floor = minimum.empty() ? p : parse(minimum);
    require(floor.publisher == p.publisher && floor.authority == p.authority, "Untrusted history keys");
    if (floor.edition == 1)
        require(floor.digest == p.digest, "Different initial approval checkpoint");
    while (!entries.empty()) {
        const auto h = header(entries.first(header_size), p.publisher, p.authority, true);
        successor(h, p);
        if (h.pin.edition == floor.edition)
            current(h, floor);
        p = h.pin;
        entries = entries.subspan(header_size);
    }
    require(p.edition >= floor.edition, "Approval history predates the trusted checkpoint");
    return p.text();
}

Evidence prove(View list, std::string_view checkpoint, View font, View detached) {
    const auto p = parse(checkpoint);
    const auto result = load(list, p.publisher, p.authority);
    current(result.info, p);
    const auto leaf = commitment(font, detached);
    const auto it = std::lower_bound(result.entries.begin(), result.entries.end(), leaf);
    require(it != result.entries.end() && *it == leaf, "Copy absent from approved set");
    (void)authenticate(font, detached, p.publisher);
    const auto index = static_cast<std::size_t>(it - result.entries.begin());
    Bytes bytes(list.begin(), list.begin()+header_size);
    put(bytes, index, 4);
    path(result.entries, index, bytes);
    return {std::move(bytes), "gmc1@" + hex(leaf)};
}

Permit Permit::open(std::string_view checkpoint, std::string_view ticket, View proof, Validity policy) {
    require(ticket.size() == 69 && ticket.starts_with("gmc1@"), "Expected an independent copy ticket");
    require(proof.size() >= header_size+4 && proof.size() <= max_proof_bytes, "Invalid approval proof size");
    const auto p = parse(checkpoint);
    const auto h = header(proof, p.publisher, p.authority);
    current(h, p);
    require(policy == Validity::until_replaced || h.expires, "Guarded verification requires an expiry");
    const auto index = static_cast<std::size_t>(integer(proof, header_size, 4));
    require(index < h.count, "Invalid approval index");
    const auto leaf = parse_hex(ticket.substr(5));
    auto siblings = proof.subspan(header_size+4);
    require(reconstruct(h.count, index, leaf, siblings) == h.root && siblings.empty(),
            "Wrong copy ticket or approval path");
    Permit result;
    result.publisher_ = p.publisher;
    result.authority_ = p.authority;
    result.leaf_ = leaf;
    result.edition_ = p.edition;
    result.expires_ = h.expires;
    return result;
}

void Permit::check_time() const { valid_time(expires_); }

ownership::Claim Permit::verify(View font, View detached) const {
    check_time();
    require(commitment(font, detached) == leaf_, "Incorrect font, record or approval mode");
    auto claim = authenticate(font, detached, publisher_);
    check_time();
    return claim;
}
} // namespace glyphometry::approval
