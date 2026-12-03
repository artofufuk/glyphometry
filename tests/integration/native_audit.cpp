#include <glyphometry/font.hpp>

#include <boost/json.hpp>

#include <algorithm>
#include <array>
#include <climits>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace fs = std::filesystem;
namespace json = boost::json;

void require(bool value, const std::string& error) {
    if (!value) throw std::runtime_error(error);
}

// Count crossings to the right. With the whole control hull on that ray's
// side, intermediate crossings cancel and only the endpoint levels matter.
std::optional<int> ray(const Segment& curve, const Point& p, unsigned depth, unsigned& remaining) {
    if (remaining == 0 || curve.size() < 2 || curve.size() > 4) return {};
    --remaining;
    bool left = true, right = true, below = true, above = true;
    for (const Point& q : curve) {
        left &= q.x < p.x;
        right &= q.x > p.x;
        below &= q.y < p.y;
        above &= q.y > p.y;
    }
    if (left || below || above) return 0;
    const Point& a = curve.front();
    const Point& b = curve.back();
    const int change = int(b.y > p.y) - int(a.y > p.y);
    if (right) return change;
    if (a == p || b == p) return {};
    if (curve.size() == 2) {
        if (a.y == b.y) return {};
        const Rational x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
        if (x == p.x) return {};
        return x > p.x ? change : 0;
    }
    if (depth == 64) return {};
    Segment row = curve, first, second;
    while (true) {
        first.push_back(row.front());
        second.push_back(row.back());
        if (row.size() == 1) break;
        for (std::size_t i = 0; i + 1 < row.size(); ++i)
            row[i] = {(row[i].x + row[i + 1].x) / 2, (row[i].y + row[i + 1].y) / 2};
        row.pop_back();
    }
    std::reverse(second.begin(), second.end());
    auto u = ray(first, p, depth + 1, remaining);
    if (!u) return {};
    auto v = ray(second, p, depth + 1, remaining);
    if (!v) return {};
    return *u + *v;
}

std::optional<int> signed_winding(const Outline& shape, const Point& p) {
    unsigned remaining = 65536;
    int sum = 0;
    for (const Contour& contour : shape.contours) {
        for (const Segment& edge : contour) {
            auto n = ray(edge, p, 0, remaining);
            if (!n) return {};
            sum += *n;
        }
    }
    return sum;
}

std::vector<Segment> segments(const Outline& shape, const Point& shift, bool reverse) {
    std::vector<Segment> out;
    for (const Contour& contour : shape.contours) {
        for (Segment s : contour) {
            for (Point& p : s) {
                p.x += shift.x;
                p.y += shift.y;
            }
            if (reverse) std::reverse(s.begin(), s.end());
            out.push_back(std::move(s));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool verifies(const Outline& old_shape, const Outline& new_shape, const Result& result) {
    if (result.decision != "different" || !result.witness || !result.winding ||
        old_shape.units_per_em != new_shape.units_per_em || old_shape.frame != new_shape.frame)
        return false;
    const auto old_w = signed_winding(old_shape, *result.witness);
    const auto new_w = signed_winding(new_shape, *result.witness);
    if (!old_w || !new_w || (*old_w != 0) == (*new_w != 0) ||
        *result.winding != std::array<int, 2>{*old_w, *new_w})
        return false;
    if ((result.method == "translated_witness") != bool(result.translation)) return false;
    if (result.translation) {
        if (*result.translation == Point{}) return false;
        const auto candidate = segments(new_shape, {}, false);
        if (segments(old_shape, *result.translation, false) != candidate &&
            segments(old_shape, *result.translation, true) != candidate)
            return false;
    }
    return true;
}

GlyphId id(const Font& font, std::uint32_t scalar) {
    return font.mappings().at({scalar});
}

void require_shift(const Font& a, const Font& b, std::uint32_t scalar, const Point& shift) {
    const Outline left = a.outline(id(a, scalar)), right = b.outline(id(b, scalar));
    Result result = compare(left, right);
    require(result.translation && *result.translation == shift && verifies(left, right, result),
            "Expected an independently verified translation at code point " + std::to_string(scalar));
    Result wrong = result;
    wrong.translation->x += 1;
    require(!verifies(left, right, wrong), "Accepted a corrupted translation");
    wrong = result;
    wrong.witness = Point{900000, 900000};
    require(!verifies(left, right, wrong), "Accepted a displaced witness");
    wrong = result;
    for (int& winding : *wrong.winding)
        if (winding != 0) winding *= 2;
    require(!verifies(left, right, wrong), "Accepted a corrupted signed winding");
}

void require_equal(const Font& a, const Font& b, GlyphId x, GlyphId y) {
    const auto left = a.outline(x), right = b.outline(y);
    require(segments(left, {}, false) == segments(right, {}, false), "Equal control geometry disagrees");
    require(compare(left, right).decision == "equal", "Expected equal control");
}

struct Fixture {
    std::string label, left, right, left_hash, right_hash;
    std::size_t left_glyphs, right_glyphs;
};

const std::array<Fixture, 3> fixtures = {{
    {"historical", "historical/DejaVuSans-2.35.ttf", "historical/DejaVuSans-2.36.ttf",
     "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22",
     "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2d", 6241, 6253},
    {"holdout", "fira/baseline.ttf", "fira/candidate.ttf",
     "c6301209678cd07a18d275736864590125470ded22f1341183286963bb054b2b",
     "b6ff9bcc74564e46d0317095b7049a5be1776983d36a1cbf863d0747ecf50216", 7, 7},
    {"bangers", "bangers/Bangers-2.000.ttf", "bangers/Bangers-2.100.ttf",
     "6c5874194064636ba5247288704aa31f3b48345df405598a0f4cee4b066a7009",
     "1f9bcc5a779979918a0b8bbff38c87378040f0e52a45eecd47be7b2c6da363c2", 586, 593}
}};

void controls(const Fixture& fixture, const Font& a, const Font& b) {
    require(a.sha256() == fixture.left_hash && b.sha256() == fixture.right_hash, "Fixture bytes changed");
    require(a.glyph_count() == fixture.left_glyphs && b.glyph_count() == fixture.right_glyphs,
            "Wrong glyph counts");
    if (fixture.label == "historical") {
        require(a.units_per_em() == 2048 && b.units_per_em() == 2048, "Wrong DejaVu UPM");
        require_shift(a, b, 0x20ba, {0, -5});
        require_equal(a, b, id(a, 'A'), id(b, 'A'));
        require(!a.mappings().contains({0x1f643}) && b.mappings().contains({0x1f643}), "Missing emoji addition");
        require(b.outline(id(b, 0x1f643)).contours.size() == 5, "Wrong emoji contour count");
        const Point independent_point{400, 1495};
        require(signed_winding(a.outline(id(a, 0x20ba)), independent_point) == -1 &&
                signed_winding(b.outline(id(b, 0x20ba)), independent_point) == 0,
                "Lira reference point disagrees");
    } else if (fixture.label == "holdout") {
        require(a.units_per_em() == 1000 && b.units_per_em() == 1000 &&
                a.mappings().size() == 6 && b.mappings().size() == 6, "Wrong held-out inventory");
        require_shift(a, b, 'S', {-1, 0});
        require_shift(a, b, 'o', {0, 1});
        require_shift(a, b, 'g', {1, -2});
        require_equal(a, b, 0, 0);
        for (unsigned scalar : {'A', 'H', ' '}) require_equal(a, b, id(a, scalar), id(b, scalar));
    } else {
        require_equal(a, b, id(a, '*'), id(b, '*'));
        auto left = a.outline(id(a, 0x0138)), right = b.outline(id(b, 0x0138));
        const Point independent_point{300, Rational(59) / 2};
        require(signed_winding(left, independent_point) == -1 && signed_winding(right, independent_point) == 0,
                "Bangers reference point disagrees");
        require(verifies(left, right, compare(left, right)), "Bangers reference change missed");
    }
}

using JsonObject = json::object;
const JsonObject& object_at(const JsonObject& o, const char* key) { return o.at(key).as_object(); }
const json::array& array_at(const JsonObject& o, const char* key) { return o.at(key).as_array(); }

std::int64_t integer(const json::value& v) {
    if (v.is_int64()) return v.as_int64();
    require(v.is_uint64() && v.as_uint64() <= std::uint64_t(INT64_MAX), "Expected an integer");
    return static_cast<std::int64_t>(v.as_uint64());
}

std::string str(const json::value& v) {
    const auto& s = v.as_string();
    return {s.data(), s.size()};
}

Point json_point(const json::array& v) {
    require(v.size() == 2, "Point requires two coordinates");
    return {Rational(str(v[0])), Rational(str(v[1]))};
}

std::string label_mapping(const Mapping& mapping) {
    std::ostringstream out;
    out << std::uppercase << std::hex;
    for (std::size_t i = 0; i < mapping.size(); ++i) {
        if (i) out << ' ';
        out << "U+" << std::setw(4) << std::setfill('0') << mapping[i];
    }
    return out.str();
}

class Inventory {
    const Font& font_;
    std::map<std::string, GlyphId> mappings_;
    std::set<std::string> reported_;
    std::set<GlyphId> paired_, unpaired_;
public:
    Inventory(const Font& font, const JsonObject& metadata) : font_(font) {
        require(str(metadata.at("sha256")) == font.sha256() &&
                integer(metadata.at("glyph_count")) == static_cast<std::int64_t>(font.glyph_count()) &&
                integer(metadata.at("units_per_em")) == font.units_per_em() &&
                integer(metadata.at("unicode_mappings")) == static_cast<std::int64_t>(font.mappings().size()),
                "Report input identity or inventory metadata differs");
        for (const auto& [key, value] : font.mappings()) mappings_.emplace(label_mapping(key), value);
    }
    GlyphId identify(const JsonObject& ref) const {
        const auto n = integer(ref.at("gid"));
        require(n >= 0 && std::size_t(n) < font_.glyph_count() &&
                font_.names().at(std::size_t(n)) == str(ref.at("name")), "Bad glyph identifier");
        return static_cast<GlyphId>(n);
    }
    GlyphId pair(const JsonObject& ref) {
        auto gid = identify(ref);
        paired_.insert(gid);
        return gid;
    }
    void mapping(const std::string& name, GlyphId gid) {
        auto found = mappings_.find(name);
        require(found != mappings_.end() && found->second == gid && reported_.insert(name).second,
                "Wrong, unknown or duplicate mapping " + name);
    }
    bool contains(const std::string& name) const {
        return mappings_.contains(name);
    }
    void finish(const json::array& unmatched) {
        for (const auto& e : unmatched) {
            auto gid = identify(e.as_object());
            require(!paired_.contains(gid) && unpaired_.insert(gid).second, "Unexpected unpaired GID");
        }
        require(reported_.size() == mappings_.size() && paired_.size() + unpaired_.size() == font_.glyph_count(),
                "Report omitted some mappings or glyph IDs");
    }
};

struct Totals {std::size_t rows = 0, witnesses = 0, shifts = 0;};

Totals audit_report(const fs::path& report, const Font& a, const Font& b) {
    std::ifstream f(report, std::ios::binary);
    require(f.is_open(), "Cannot open " + report.string());
    auto doc = json::parse(std::string(std::istreambuf_iterator<char>(f), {}));
    const auto& root = doc.as_object();
    require(str(root.at("schema")) == "glyphometry.scan/1", "Unsupported report schema");
    Inventory left(a, object_at(root, "left")), right(b, object_at(root, "right"));
    std::map<std::string, std::int64_t> counts;
    std::set<std::pair<GlyphId, GlyphId>> seen_pairs;
    Totals t;
    for (const auto& value : array_at(root, "pairs")) {
        const auto& row = value.as_object();
        const auto l = left.pair(object_at(row, "left")), r = right.pair(object_at(row, "right"));
        require(seen_pairs.emplace(l, r).second, "Repeated glyph pair");
        for (const auto& k : array_at(row, "mappings")) {
            left.mapping(str(k), l);
            right.mapping(str(k), r);
        }
        ++t.rows;
        Result result;
        result.decision = str(row.at("decision"));
        require(result.decision == "equal" || result.decision == "inconclusive" || result.decision == "different",
                "Unknown report decision");
        ++counts[result.decision];
        if (result.decision != "different") continue;
        result.method = str(row.at("method"));
        result.witness = json_point(array_at(row, "witness"));
        const auto& winding = array_at(row, "winding");
        require(winding.size() == 2, "Two winding numbers required");
        const auto w0 = integer(winding[0]), w1 = integer(winding[1]);
        require(w0 >= INT_MIN && w0 <= INT_MAX && w1 >= INT_MIN && w1 <= INT_MAX, "Winding out of range");
        result.winding = std::array{int(w0), int(w1)};
        if (row.contains("translation")) result.translation = json_point(array_at(row, "translation"));
        require(verifies(a.outline(l), b.outline(r), result), "Unverified difference at GIDs " +
                std::to_string(l) + "/" + std::to_string(r));
        ++t.witnesses;
        t.shifts += bool(result.translation);
    }
    for (const auto& value : array_at(root, "mapping_changes")) {
        const auto& change = value.as_object();
        auto side = str(change.at("side")), key = str(change.at("mapping"));
        require(side == "left" || side == "right", "Unknown mapping side");
        auto& inventory = side == "left" ? left : right;
        const auto& opposite = side == "left" ? right : left;
        require(!opposite.contains(key), "Shared mapping reported as one-sided");
        inventory.mapping(key, inventory.identify(object_at(change, "glyph")));
        ++counts[side == "left" ? "removed_mappings" : "added_mappings"];
    }
    const auto& unmatched = object_at(root, "unpaired");
    left.finish(array_at(unmatched, "left"));
    right.finish(array_at(unmatched, "right"));
    counts["unpaired_left"] = std::int64_t(array_at(unmatched, "left").size());
    counts["unpaired_right"] = std::int64_t(array_at(unmatched, "right").size());
    for (auto key : {"equal", "different", "inconclusive", "unpaired_left", "unpaired_right",
                     "added_mappings", "removed_mappings"})
        require(counts[key] == integer(object_at(root, "summary").at(key)), std::string("Summary mismatch: ") + key);
    const bool complete = counts["inconclusive"] == 0 && counts["unpaired_left"] == 0 &&
                          counts["unpaired_right"] == 0;
    const bool changed = counts["different"] || counts["added_mappings"] || counts["removed_mappings"];
    require(root.at("complete").as_bool() == complete &&
            str(root.at("status")) == (changed ? "changed" : complete ? "equal" : "incomplete"),
            "Report status disagrees with glyph and mapping decisions");
    return t;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::cerr << "Usage: glyphometry_native_audit FIXTURE_DIR [REPORT_DIR]\n";
        return 2;
    }
    try {
        for (const Fixture& fixture : fixtures) {
            const Font left(fs::path(argv[1]) / fixture.left), right(fs::path(argv[1]) / fixture.right);
            controls(fixture, left, right);
            std::cout << fixture.label << ": known controls passed";
            if (argc == 3) {
                const auto total = audit_report(fs::path(argv[2]) / (fixture.label + ".json"), left, right);
                std::cout << ", " << total.rows << " unique pairs, " << total.witnesses
                          << " checked witnesses, " << total.shifts << " checked translations";
            }
            std::cout << '\n';
        }
    } catch (const std::exception& e) {
        std::cerr << "Audit failed: " << e.what() << '\n';
        return 1;
    }
}
