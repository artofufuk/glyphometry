#include "report.hpp"

#include <algorithm>
#include <iomanip>
#include <regex>
#include <set>
#include <sstream>
#include <unordered_map>

namespace glyphometry::cli {
namespace {
std::string unicode_label(const Mapping &key) {
    std::ostringstream out;
    out << std::uppercase << std::hex << std::setfill('0');
    for (auto scalar : key) {
        if (out.tellp() > 0)
            out << ' ';
        out << "U+" << std::setw(4) << scalar;
    }
    return out.str();
}

json::object reference(const Font &f, GlyphId id) { return {{"gid", id}, {"name", f.names().at(id)}}; }

json::object describe(const Font &font, const fs::path &path) {
    json::object value{{"name", path.filename().string()},
                       {"sha256", font.sha256()},
                       {"glyph_count", font.glyph_count()},
                       {"units_per_em", font.units_per_em()},
                       {"unicode_mappings", font.mappings().size()},
                       {"stored_names", font.has_stored_names()},
                       {"outline_limitation", nullptr}};
    if (!font.limitation().empty())
        value["outline_limitation"] = font.limitation();
    return value;
}

struct Match {
    GlyphId left, right;
    std::vector<std::string> rules;
    json::array mappings;
};

struct Inventory {
    std::vector<Match> pairs;
    std::map<std::pair<GlyphId, GlyphId>, std::size_t> indices;
    std::set<GlyphId> used_left, used_right;
    json::array changes;
    std::size_t added = 0;

    void add(GlyphId a, GlyphId b, const std::string &rule, const Mapping *key = nullptr) {
        auto [it, inserted] = indices.emplace(std::make_pair(a, b), pairs.size());
        if (inserted) {
            pairs.push_back({a, b, {}, {}});
            used_left.insert(a);
            used_right.insert(b);
        }
        auto &row = pairs[it->second];
        if (std::find(row.rules.begin(), row.rules.end(), rule) == row.rules.end()) {
            row.rules.push_back(rule);
        }
        if (key)
            row.mappings.emplace_back(unicode_label(*key));
    }
};

Inventory match_inventory(const Font &a, const Font &b) {
    Inventory inv;
    std::set<Mapping> keys;
    for (const auto &[key, gid] : a.mappings())
        keys.insert(key);
    for (const auto &[key, gid] : b.mappings())
        keys.insert(key);
    for (auto &key : keys) {
        const auto left = a.mappings().find(key);
        const auto right = b.mappings().find(key);
        const bool have_left = left != a.mappings().end();
        const bool have_right = right != b.mappings().end();
        if (have_left && have_right) {
            inv.add(left->second, right->second, key.size() == 1 ? "unicode" : "variation_sequence", &key);
        } else {
            inv.changes.push_back(json::object{
                {"mapping", unicode_label(key)},
                {"side", have_left ? "left" : "right"},
                {"glyph", have_left ? reference(a, left->second) : reference(b, right->second)}});
            if (have_right)
                ++inv.added;
        }
    }

    inv.add(0, 0, "notdef_role");
    if (a.has_stored_names() && b.has_stored_names()) {
        // Repeated or adapter-generated names do not establish glyph identity.
        static const std::regex synthetic(R"((?:glyph|cid)\d+(?:\.\d+)?)", std::regex::icase);
        std::unordered_map<std::string, GlyphId> right_ids;
        std::set<std::string> ambiguous, seen;
        for (std::size_t i = 0; i < b.names().size(); ++i) {
            if (!right_ids.emplace(b.names()[i], static_cast<GlyphId>(i)).second)
                ambiguous.insert(b.names()[i]);
        }
        for (const auto &name : a.names()) {
            if (!seen.insert(name).second)
                ambiguous.insert(name);
        }
        for (std::size_t i = 0; i < a.names().size(); ++i) {
            const auto id = static_cast<GlyphId>(i);
            const auto &name = a.names()[i];
            auto r = right_ids.find(name);
            if (!inv.used_left.contains(id) && r != right_ids.end() && !inv.used_right.contains(r->second) &&
                !name.empty() && !ambiguous.contains(name) && !std::regex_match(name, synthetic)) {
                inv.add(id, r->second, "stored_name");
            }
        }
    }
    return inv;
}

json::array remaining(const Font &font, const std::set<GlyphId> &used) {
    json::array unpaired;
    for (std::size_t i = 0; i < font.glyph_count(); ++i) {
        const auto id = static_cast<GlyphId>(i);
        if (!used.contains(id))
            unpaired.push_back(reference(font, id));
    }
    return unpaired;
}
}

Scan scan(const fs::path &left, const fs::path &right, bool with_previews) {
    Font a(left), b(right);
    Inventory inv = match_inventory(a, b);
    Scan output;
    json::array rows;
    rows.reserve(inv.pairs.size());
    std::map<std::string, std::size_t> counts{{"equal", 0}, {"different", 0}, {"inconclusive", 0}};
    for (const Match &match : inv.pairs) {
        Result result;
        try {
            if (!a.limitation().empty())
                throw Unsupported(a.limitation());
            if (!b.limitation().empty())
                throw Unsupported(b.limitation());
            Outline before = a.outline(match.left), after = b.outline(match.right);
            result = compare(before, after);
            if (with_previews && output.previews.size() < 24 && result.decision != "equal" &&
                before.units_per_em == after.units_per_em) {
                auto preview = svg_preview(before, after, result);
                if (!preview.empty())
                    output.previews.emplace(rows.size(), std::move(preview));
            }
        } catch (const Unsupported &e) {
            result = {"inconclusive", "unsupported", e.what(), {}, {}, {}};
        }
        ++counts.at(result.decision);
        auto row = decision_json(result);
        row["left"] = reference(a, match.left);
        row["right"] = reference(b, match.right);
        row["match"] = json::value_from(match.rules);
        row["mappings"] = match.mappings;
        rows.push_back(std::move(row));
    }
    auto l = remaining(a, inv.used_left), r = remaining(b, inv.used_right);
    const bool complete = !counts["inconclusive"] && l.empty() && r.empty();
    const bool changed = counts["different"] || !inv.changes.empty();
    json::object summary{{"equal", counts["equal"]},
                         {"different", counts["different"]},
                         {"inconclusive", counts["inconclusive"]},
                         {"unpaired_left", l.size()},
                         {"unpaired_right", r.size()},
                         {"added_mappings", inv.added},
                         {"removed_mappings", inv.changes.size() - inv.added}};
    output.report = {{"schema", "glyphometry.scan/1"},
                     {"scope", "regularized_nonzero_fill_and_preferred_unicode_mapping"},
                     {"left", describe(a, left)},
                     {"right", describe(b, right)},
                     {"status", changed    ? "changed"
                                : complete ? "equal"
                                           : "incomplete"},
                     {"complete", complete},
                     {"summary", std::move(summary)},
                     {"pairs", std::move(rows)},
                     {"mapping_changes", std::move(inv.changes)},
                     {"unpaired", json::object{{"left", std::move(l)}, {"right", std::move(r)}}}};
    return output;
}
}
