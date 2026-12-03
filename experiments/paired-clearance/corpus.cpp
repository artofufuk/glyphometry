#include <glyphometry/font.hpp>
#include <glyphometry/paired_clearance.hpp>
#include <glyphometry/paired_clearance_verifier.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;

struct FontCase {
    const char* path;
    const char* sha256;
    bool include_capital;
};

constexpr std::array fonts{
    FontCase{"historical/DejaVuSans-2.35.ttf", "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22", false},
    FontCase{"historical/DejaVuSans-2.36.ttf", "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2d", true},
    FontCase{"atkinson/AtkinsonHyperlegible-Regular.ttf", "7fb917c89019896d0b52ee84b7cbb3304c18cb90b19a62f5e32712bd23e97669", true},
    FontCase{"bangers/Bangers-2.000.ttf", "6c5874194064636ba5247288704aa31f3b48345df405598a0f4cee4b066a7009", true}
};

struct Rectangle {
    std::size_t index;
    Rational xmin, xmax, ymin;
};

std::optional<Rectangle> rectangle(const Contour& contour, std::size_t index) {
    if (contour.size() != 4) return {};
    std::array<bool, 4> horizontal{};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto &s = contour[i], &next = contour[(i + 1) % 4];
        if (s.size() != 2 || next.empty() || s.back() != next.front()) return {};
        const auto &p = s.front(), &q = s.back();
        if ((p.x == q.x) == (p.y == q.y)) return {};
        horizontal[i] = p.y == q.y;
    }
    for (std::size_t i = 0; i < 4; ++i)
        if (horizontal[i] == horizontal[(i + 1) % 4]) return {};
    const auto& start = contour.front().front();
    Rectangle box{index, start.x, start.x, start.y};
    for (const auto& s : contour) {
        box.xmin = std::min(box.xmin, s.front().x);
        box.xmax = std::max(box.xmax, s.front().x);
        box.ymin = std::min(box.ymin, s.front().y);
    }
    return box;
}

struct Roles {
    std::vector<std::size_t> body;
    std::size_t left, right;
};

std::optional<Roles> isolated_marks(const Outline& outline) {
    std::vector<Rectangle> boxes;
    for (std::size_t i = 0; i < outline.contours.size(); ++i)
        if (auto box = rectangle(outline.contours[i], i)) boxes.push_back(*box);
    std::optional<Roles> selected;
    for (const auto& left : boxes) {
        for (const auto& right : boxes) {
            if (left.xmax >= right.xmin) continue;
            Roles roles{{}, left.index, right.index};
            const auto& floor = std::min(left.ymin, right.ymin);
            bool isolated = true;
            for (std::size_t i = 0; i < outline.contours.size(); ++i) {
                if (i == left.index || i == right.index) continue;
                roles.body.push_back(i);
                for (const auto& segment : outline.contours[i])
                    for (const auto& p : segment)
                        if (p.y >= floor) isolated = false;
            }
            if (isolated && !roles.body.empty()) {
                if (selected) return {};
                selected = std::move(roles);
            }
        }
    }
    return selected;
}

std::string indices(const std::vector<std::size_t>& ids) {
    std::string result;
    for (const auto i : ids) {
        if (!result.empty()) result += ',';
        result += std::to_string(i);
    }
    return result;
}

std::string interval(const GapInterval& bounds) {
    return "[" + bounds.lower.str() + "," + bounds.upper.str() + "]";
}

std::string interval(const std::optional<GapInterval>& bounds) {
    return bounds ? interval(*bounds) : "-";
}

struct Seen {
    std::string name;
    Outline outline;
};

std::string duplicate(const std::vector<Seen>& seen, const Outline& o) {
    for (const auto& s : seen)
        if (s.outline.units_per_em == o.units_per_em && s.outline.frame == o.frame && s.outline.contours == o.contours)
            return s.name;
    return "-";
}

bool inspect(const Font& font, const std::string& filename, unsigned scalar, std::vector<Seen>& seen) {
    const auto key = scalar == 0xd6 ? "u+00d6" : "u+00f6";
    const auto mapping = font.mappings().find({scalar});
    std::cout << filename << '\t' << font.sha256() << '\t' << key << '\t' << font.units_per_em() << '\t';
    if (mapping == font.mappings().end()) {
        std::cout << "-\t-\t-\t-\t-\tmissing_mapping\tnot_run\t-\t-\t-\t-\t-\n";
        return true;
    }
    const auto gid = mapping->second;
    const auto outline = font.outline(gid);
    const auto previous = duplicate(seen, outline);
    seen.push_back({filename + "/" + key, outline});
    std::cout << gid << '\t' << previous << '\t';
    const auto roles = isolated_marks(outline);
    if (!roles) {
        std::cout << "-\t-\t-\tno_unique_upper_rectangles\tnot_run\t-\t-\t-\t-\t-\n";
        return true;
    }
    std::cout << indices(roles->body) << '\t' << roles->left << '\t' << roles->right << '\t';
    const Outline body = select_contours(outline, roles->body);
    const Outline left = select_contours(outline, {roles->left});
    const Outline right = select_contours(outline, {roles->right});
    const PairedClearanceQuery query{{-32, 32}, 152, 24};
    const auto result = paired_clearance(body, left, right, query);
    if (!result.proof) {
        std::cout << result.reason << "\tnot_run\t-\t-\t-\t-\t-\n";
        return true;
    }
    const auto& p = *result.proof;
    std::string reason;
    if (!verification::verify_paired_clearance(body, left, right, query, p, reason)) {
        std::cout << "produced\trejected\t-\t-\t-\t-\t" << reason << '\n';
        return false;
    }
    const auto feasibility = p.feasible_inner ? "nonempty" : p.feasible_outer ? "undetermined" : "empty";
    std::cout << "measured\taccepted\t" << interval(p.optimum_x) << '\t' << interval(p.optimum_gap)
              << '\t' << interval(p.feasible_inner) << '\t' << interval(p.feasible_outer) << '\t' << feasibility << '\n';
    return true;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("usage: glyphometry-paired-corpus fixtures");
    std::cout << "# shift=[-32,32] threshold=152 font_units depth=24 frame=glyph-origin-x-right-y-up\n"
              << "font\tsha256\tscalar\tupm\tgid\tsame_outline_as\tbody\tleft\tright\tstatus\tverifier"
                 "\toptimum_shift\toptimum_gap\tfeasible_inner\tfeasible_outer\tfeasibility\n";
    std::vector<Seen> seen;
    bool ok = true;
    for (const auto& item : fonts) {
        const Font font(std::filesystem::path(argv[1]) / item.path);
        if (font.sha256() != item.sha256) throw std::runtime_error(std::string("font digest mismatch: ") + item.path);
        const auto filename = std::filesystem::path(item.path).filename().string();
        if (item.include_capital) {
            if (!inspect(font, filename, 0xd6, seen)) ok = false;
        } else {
            seen.push_back({filename + "/u+00d6", font.outline(font.mappings().at({0xd6}))});
        }
        if (!inspect(font, filename, 0xf6, seen)) ok = false;
    }
    return ok && std::cout ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
