#include "packet.hpp"
#include <glyphometry/paired_clearance_verifier.hpp>

#include <algorithm>
#include <iostream>

namespace {
using namespace paired_example;
using boost::multiprecision::cpp_int;

// A duplicate object member is lost in a JSON DOM. Every syntactic colon
// outside a string must correspond to one retained member in the parsed tree.
std::size_t members(const json::value &v) {
    std::size_t n = 0;
    if (v.is_object()) {
        n = v.as_object().size();
        for (const auto &field : v.as_object()) n += members(field.value());
    } else if (v.is_array()) {
        for (const auto &child : v.as_array()) n += members(child);
    }
    return n;
}

json::value read_packet(const fs::path &path) {
    const auto bytes = read_file(path);
    const auto parsed = json::parse(bytes);
    bool quoted = false, escaped = false;
    std::size_t fields = 0;
    for (char c : bytes) {
        if (escaped) escaped = false;
        else if (quoted && c == '\\') escaped = true;
        else if (c == '"') quoted = !quoted;
        else if (!quoted && c == ':') ++fields;
    }
    require(fields == members(parsed), "duplicate packet field");
    return parsed;
}

Rational number(const json::value &v) {
    const auto &s = v.as_string();
    const std::string_view text(s.data(), s.size());
    auto digits = [](std::string_view word) {
        require(!word.empty() && word.size() <= 1234 && (word.size() == 1 || word.front() != '0') &&
                std::all_of(word.begin(), word.end(), [](char c) { return '0' <= c && c <= '9'; }),
                "invalid rational encoding");
        cpp_int n{std::string(word)};
        require((n >> 4096) == 0, "rational exceeds 4096 bits");
        return n;
    };
    const auto slash = text.find('/');
    auto part = text.substr(0, slash);
    const bool negative = part.starts_with('-');
    if (negative) part.remove_prefix(1);
    cpp_int n = digits(part);
    const cpp_int d = slash == text.npos ? cpp_int(1) : digits(text.substr(slash + 1));
    require(d > 0, "zero denominator");
    const Rational result(negative ? -n : n, d);
    require(result.str() == text, "expected canonical fraction");
    return result;
}

GapInterval range(const json::value &v) {
    const auto &a = v.as_array();
    require(a.size() == 2, "expected two endpoints");
    const GapInterval result{number(a[0]), number(a[1])};
    require(result.lower <= result.upper, "reversed interval");
    return result;
}

std::optional<GapInterval> optional_range(const json::value &v) {
    if (v.is_null()) return std::nullopt;
    return range(v);
}

cpp_int floor_rational(const Rational &q) {
    const auto n = numerator(q), d = denominator(q);
    cpp_int k = n / d;
    if (n < 0 && n % d != 0) --k;
    return k;
}

// Signed indices k for which k*step lies in both closed intervals. Clipping
// to the experimental domain bounds the resulting indices by 512 in magnitude.
using Indices = std::optional<std::pair<int, int>>;
Indices grid_indices(const std::optional<GapInterval> &range, const GapInterval &domain, const Rational &step) {
    if (!range) return std::nullopt;
    const auto lo = std::max(domain.lower, range->lower), hi = std::min(domain.upper, range->upper);
    if (lo > hi) return std::nullopt;
    const cpp_int first = -floor_rational(-lo / step), last = floor_rational(hi / step);
    if (first > last) return std::nullopt;
    return std::pair{first.convert_to<int>(), last.convert_to<int>()};
}

json::array grids(const PairedClearanceQuery &q, const PairedClearanceProof &p) {
    auto count = [](const Indices &r) { return r ? r->second - r->first + 1 : 0; };
    auto ends = [](const Indices &r) -> json::value {
        if (!r) return nullptr;
        return json::array{r->first, r->second};
    };
    json::array rows;
    for (int denominator : {1, 2, 4, 8, 16}) {
        const Rational step(1, denominator);
        const auto inner = grid_indices(p.feasible_inner, q.shifts, step);
        const auto outer = grid_indices(p.feasible_outer, q.shifts, step);
        rows.emplace_back(json::object{{"step", step.str()}, {"count_min", count(inner)}, {"count_max", count(outer)},
                                       {"certain_indices", ends(inner)}, {"possible_indices", ends(outer)}});
    }
    return rows;
}
}

int main(int argc, char **argv) try {
    using namespace paired_example;
    if (argc < 3 || argc > 5) {
        std::cerr << "usage: glyphometry-verify-paired fixtures packet.json [expected-threshold [expected-depth]]\n";
        return 2;
    }
    const auto f = load(argv[1]);
    const auto packet = read_packet(argv[2]);
    const auto &root = packet.as_object();
    require(root.size() == 4 && root.at("schema") == schema && root.at("input") == f.binding,
            "packet binding does not match this font and manifest");
    const auto &query = root.at("query").as_object();
    require(query.size() == 3 && query.at("shifts") == json::array{"-32", "32"}, "unexpected shift domain");
    const auto &level = query.at("depth");
    require(level.is_int64() || level.is_uint64(), "expected integer depth");
    const auto levels = level.to_number<unsigned>();
    require(levels >= 1 && levels <= 48, "depth must be from 1 to 48");
    const auto &s = query.at("threshold").as_string();
    const std::string_view field(s.data(), s.size());
    const PairedClearanceQuery q{{-32, 32}, threshold(field), levels};
    require(q.threshold.str() == field, "expected canonical threshold");
    if (argc >= 4) require(q.threshold == threshold(argv[3]), "unexpected threshold");
    if (argc == 5) require(q.depth == depth(argv[4]), "unexpected depth");
    const auto &proof = root.at("proof").as_object();
    require(proof.size() == 4, "unexpected proof fields");
    const PairedClearanceProof p{range(proof.at("optimum_x")), range(proof.at("optimum_gap")),
                                 optional_range(proof.at("feasible_inner")), optional_range(proof.at("feasible_outer"))};
    std::string reason;
    if (!verification::verify_paired_clearance(f.body, f.left, f.right, q, p, reason))
        throw std::invalid_argument(reason);
    const json::object result{{"status", "verified"}, {"query", query}, {"proof", proof}, {"grids", grids(q, p)}};
    std::cout << json::serialize(result) << '\n';
    return std::cout ? 0 : 2;
} catch (const std::exception &e) {
    std::cerr << "rejected: " << e.what() << '\n';
    return 1;
}
