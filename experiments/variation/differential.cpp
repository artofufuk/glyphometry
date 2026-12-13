#include "../reader/freetype_outline.hpp"
#include <glyphometry/variable.hpp>
#include FT_MULTIPLE_MASTERS_H

#include <algorithm>
#include <array>
#include <charconv>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using Axes = std::span<const VariationAxis>;
using Position = std::vector<Rational>;

constexpr std::string_view usage =
    "usage: glyphometry-variable-differential FONT [--all | GID ...] [--at TAG=DECIMAL ...] [--join C S] [--exact] [--fixed]\n"
    "Default sample: up to 32 glyphs. Coordinates are normalized, after avar, on the 2.14 grid.\n"
    "Use --join C S with one glyph ID for the tangent at contour C, segment S. Both indices start at 0.\n"
    "Use --at for one position with other axes at zero. --exact fails on any coordinate difference.\n"
    "Use --fixed to compare 26.6 sampled outlines only with unhinted UPEM output.\n";

void check_face(const Library &lib, const Face &ref, const VariableFont &native) {
    if (native.font().units_per_em() != ref.face->units_per_EM ||
        native.font().glyph_count() != static_cast<std::size_t>(ref.face->num_glyphs))
        throw std::runtime_error("Units or glyph inventory differ");
    FT_MM_Var *raw = nullptr;
    checked(FT_Get_MM_Var(ref.face, &raw), "FT_Get_MM_Var");
    const auto release = [&](FT_MM_Var *p) { FT_Done_MM_Var(lib.lib, p); };
    const std::unique_ptr<FT_MM_Var, decltype(release)> meta(raw, release);
    const auto &axes = native.space().axes();
    if (axes.empty() || axes.size() != meta->num_axis)
        throw std::runtime_error("Empty or differing axis inventories");
    for (std::size_t i = 0; i < axes.size(); ++i) {
        const auto &a = axes[i];
        const auto &b = meta->axis[i];
        if (FT_MAKE_TAG(a.tag[0], a.tag[1], a.tag[2], a.tag[3]) != b.tag ||
            a.minimum * 65536 != b.minimum || a.default_value * 65536 != b.def || a.maximum * 65536 != b.maximum)
            throw std::runtime_error("Axis metadata differ at index " + std::to_string(i));
    }
}

std::size_t axis_index(Axes axes, std::string_view tag, std::size_t fallback) {
    for (std::size_t i = 0; i < axes.size(); ++i)
        if (axes[i].tag == tag)
            return i;
    return fallback;
}

// Sweep two axes, preferring weight and width. Bound the probe count
// independently of the number of axes. An absent side stays at zero.
std::vector<Position> probes(Axes axes) {
    const std::size_t u = axis_index(axes, "wght", 0);
    std::size_t v = axis_index(axes, "wdth", axes.size());
    if ((v == u || v == axes.size()) && axes.size() > 1)
        v = u == 0 ? 1 : 0;
    const auto clip = [&](std::size_t i, Rational value) -> Rational {
        const auto &a = axes[i];
        if ((value < 0 && a.minimum == a.default_value) || (value > 0 && a.maximum == a.default_value))
            return 0;
        return value;
    };
    std::vector<Position> result;
    const auto add = [&](Rational x, Rational y) {
        Position p(axes.size());
        p[u] = clip(u, x);
        if (v < axes.size() && v != u)
            p[v] = clip(v, y);
        if (std::find(result.begin(), result.end(), p) == result.end())
            result.push_back(std::move(p));
    };
    for (int x : {0, 1, -1})
        for (int y : {0, -1, 1})
            add(x, y);
    add(Rational(1, 2), -1);
    add(Rational(1, 2), Rational(-1, 2));
    add(Rational(-3, 8), Rational(5, 16));
    add(Rational(7, 16), Rational(-5, 16));
    return result;
}

Rational coordinate(std::string_view token) {
    const bool minus = token.starts_with('-');
    if (minus)
        token.remove_prefix(1);
    if (token.empty() || (token.size() != 1 && (token.size() < 3 || token.size() > 16 || token[1] != '.')) ||
        (token[0] != '0' && token[0] != '1'))
        throw std::invalid_argument("Expected a normalized decimal such as -0.5");
    std::int64_t value = token[0] - '0', scale = 1;
    for (std::size_t i = 2; i < token.size(); ++i) {
        if (token[i] < '0' || token[i] > '9')
            throw std::invalid_argument("Expected decimal digits");
        value = value * 10 + token[i] - '0';
        scale *= 10;
    }
    const Rational result(minus ? -value : value, scale);
    if (value > scale || denominator(Rational(result * 16384)) != 1)
        throw std::invalid_argument("Coordinate must lie on the normalized 2.14 grid in [-1,1]");
    return result;
}

std::size_t index_argument(std::string_view token) {
    std::size_t result{};
    const auto end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::invalid_argument("Expected a nonnegative index: " + std::string(token));
    return result;
}

struct Join {
    std::size_t contour, segment;
};

std::string turn(const std::vector<Contour> &contours, Join join) {
    const auto &path = contours.at(join.contour);
    const auto &next = path.at(join.segment);
    const auto &prev = path.at(join.segment ? join.segment - 1 : path.size() - 1);
    const auto &p = next.front(), &q = prev[prev.size() - 2], &r = next[1];
    if (p == q || p == r)
        return "stationary";
    const Point a{p.x - q.x, p.y - q.y}, b{r.x - p.x, r.y - p.y};
    const Rational dot = a.x * b.x + a.y * b.y;
    if (dot <= 0)
        return "nonacute";
    return Rational(abs(a.x * b.y - a.y * b.x) / dot).str();
}

struct Options {
    std::set<GlyphId> ids;
    std::vector<Position> locations;
    std::optional<Join> join;
    bool exact{}, fixed{};
};

Options parse(int argc, char **argv, Axes axes, std::size_t count) {
    Options result;
    bool all = false;
    Position requested(axes.size());
    std::set<std::size_t> assigned;
    for (int i = 2; i < argc; ++i) {
        const std::string_view s(argv[i]);
        if (s == "--all" && !all) {
            all = true;
        } else if (s == "--exact" && !result.exact) {
            result.exact = true;
        } else if (s == "--fixed" && !result.fixed) {
            result.fixed = true;
        } else if (s == "--join" && !result.join && i + 2 < argc) {
            result.join = Join{index_argument(argv[i + 1]), index_argument(argv[i + 2])};
            i += 2;
        } else if (s == "--at" && i + 1 < argc) {
            const std::string_view assignment(argv[++i]);
            const auto index = axis_index(axes, assignment.substr(0, 4), axes.size());
            if (assignment.size() < 6 || assignment[4] != '=' || index == axes.size() || !assigned.insert(index).second)
                throw std::invalid_argument("Missing, unknown or duplicate axis assignment");
            requested[index] = coordinate(assignment.substr(5));
        } else {
            const auto id = index_argument(s);
            if (id >= count || !result.ids.insert(static_cast<GlyphId>(id)).second)
                throw std::invalid_argument("Invalid or duplicate glyph ID: " + std::string(s));
        }
    }
    if (all && !result.ids.empty())
        throw std::invalid_argument("Cannot combine --all and glyph IDs");
    if (result.join && result.ids.size() != 1)
        throw std::invalid_argument("--join requires one glyph ID");
    if (result.ids.empty()) {
        const auto n = all ? count : std::min<std::size_t>(count, 32);
        for (std::size_t i = 0; i < n; ++i)
            result.ids.insert(static_cast<GlyphId>(n == 1 ? 0 : i * (count - 1) / (n - 1)));
    }
    if (assigned.empty())
        result.locations = probes(axes);
    else
        result.locations.push_back(std::move(requested));
    return result;
}

// Preserve zero-length lines between distinct stored points, including
// the closing edge. Dropping them would shift all later control indices.
int line(const FT_Vector *to, void *context) {
    auto &p = *static_cast<Paths *>(context);
    auto next = Paths::convert(to);
    p.contours.back().push_back({p.here, next});
    p.here = std::move(next);
    return 0;
}

std::vector<Contour> read(const Face &ref, GlyphId id, int scale) {
    const FT_Int32 mode = scale == 1 ? flags : flags & ~FT_LOAD_NO_SCALE;
    checked(FT_Load_Glyph(ref.face, id, mode), "FT_Load_Glyph");
    const auto slot = ref.face->glyph;
    if (slot->format != FT_GLYPH_FORMAT_OUTLINE)
        throw std::runtime_error("Expected an outline");
    checked(FT_Outline_Check(&slot->outline), "FT_Outline_Check");
    Paths p;
    const FT_Outline_Funcs ops{Paths::move, line, Paths::conic, Paths::cubic, 1, 0};
    checked(FT_Outline_Decompose(&slot->outline, &ops, &p), "FT_Outline_Decompose");
    // FreeType closes a singleton on-curve point with one degenerate line.
    std::erase_if(p.contours, [](const Contour &c) { return c.empty() || (c.size() == 1 && c.front().size() == 2); });
    return std::move(p.contours);
}

struct Sample {
    GlyphId gid{};
    std::size_t contour{}, segment{}, control{};
    Point native, reference;
};

struct Stats {
    std::size_t matched{}, different{}, structure{}, controls{}, exact{}, over_half{}, integral{}, integral_different{};
    Rational worst{};
    Sample sample;
    std::string native_turn, reference_turn;

    bool compare(GlyphId gid, const Outline &native, const std::vector<Contour> &ref, int scale) {
        const auto &paths = native.contours;
        if (paths.size() != ref.size())
            return false;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            if (paths[i].size() != ref[i].size())
                return false;
            for (std::size_t j = 0; j < paths[i].size(); ++j)
                if (paths[i][j].size() != ref[i][j].size())
                    return false;
        }
        bool equal = true;
        for (std::size_t i = 0; i < paths.size(); ++i)
            for (std::size_t j = 0; j < paths[i].size(); ++j)
                // Count the end of each segment once, as the next start.
                for (std::size_t k = 0; k + 1 < paths[i][j].size(); ++k) {
                    const auto &a = paths[i][j][k], &b = ref[i][j][k];
                    const Rational dx = abs(a.x * scale - b.x), dy = abs(a.y * scale - b.y);
                    const Rational &error = std::max(dx, dy);
                    const bool whole = denominator(a.x) == 1 && denominator(a.y) == 1;
                    ++controls;
                    integral += whole;
                    if (error == 0) {
                        ++exact;
                        continue;
                    }
                    equal = false;
                    integral_different += whole;
                    over_half += 2 * error > 1;
                    if (error > worst) {
                        worst = error;
                        sample = {gid, i, j, k, a, {b.x / scale, b.y / scale}};
                    }
                }
        matched += equal;
        different += !equal;
        return true;
    }

    void print(int scale) const {
        std::cout << " mode=" << (scale == 1 ? "no_scale" : "upem_26.6") << " matched=" << matched
                  << " different=" << different << " structure=" << structure << " controls=" << controls
                  << " exact=" << exact << " over_half_quantum=" << over_half
                  << " integral=" << integral << " integral_different=" << integral_different
                  << " max_error=" << worst / scale;
        if (worst != 0)
            std::cout << " gid=" << sample.gid << " contour=" << sample.contour << " segment=" << sample.segment
                      << " control=" << sample.control << " native=(" << sample.native.x << ',' << sample.native.y
                      << ") freetype=(" << sample.reference.x << ',' << sample.reference.y << ')';
        if (!native_turn.empty())
            std::cout << " native_tangent=" << native_turn << " freetype_tangent=" << reference_turn;
        std::cout << '\n';
    }
};

int run(const VariableFont &native, const Face &ref, const Options &opts) {
    const auto &axes = native.space().axes();
    bool failed = false;
    for (const auto &pos : opts.locations) {
        std::vector<FT_Fixed> location;
        for (const auto &v : pos)
            location.push_back((v * 65536).convert_to<FT_Fixed>());
        checked(FT_Set_Var_Blend_Coordinates(ref.face, static_cast<FT_UInt>(axes.size()), location.data()),
                "FT_Set_Var_Blend_Coordinates");
        std::vector<FT_Fixed> observed(axes.size());
        checked(FT_Get_Var_Blend_Coordinates(ref.face, static_cast<FT_UInt>(axes.size()), observed.data()),
                "FT_Get_Var_Blend_Coordinates");
        if (observed != location)
            throw std::runtime_error("FreeType changed the normalized location");
        const auto upem = ref.face->units_per_EM;
        checked(FT_Set_Pixel_Sizes(ref.face, upem, upem), "FT_Set_Pixel_Sizes");
        std::array<Stats, 2> stats;
        constexpr std::array<int, 2> scale{1, 64};
        std::size_t unsupported = 0;
        for (const auto id : opts.ids) {
            try {
                const auto precision = opts.fixed ? OutlinePrecision::fixed_26_6 : OutlinePrecision::exact;
                const auto shape = native.glyph(id).sample(pos, {precision});
                for (std::size_t m = opts.fixed ? 1 : 0; m < stats.size(); ++m) {
                    const auto reference = read(ref, id, scale[m]);
                    if (!stats[m].compare(id, shape, reference, scale[m])) {
                        if (!stats[m].structure++)
                            std::cerr << "structure mismatch at glyph " << id << " scale " << scale[m] << '\n';
                        failed = true;
                    } else if (opts.join) {
                        stats[m].native_turn = turn(shape.contours, *opts.join);
                        stats[m].reference_turn = turn(reference, *opts.join);
                    }
                }
            } catch (const Unsupported &e) {
                if (!unsupported++)
                    std::cerr << "unsupported glyph " << id << " (" << e.what() << ")\n";
                failed = true;
            }
        }
        for (std::size_t m = opts.fixed ? 1 : 0; m < stats.size(); ++m) {
            std::cout << "position=";
            for (std::size_t i = 0; i < axes.size(); ++i)
                std::cout << (i ? "," : "") << axes[i].tag << '=' << pos[i];
            std::cout << " unsupported=" << unsupported;
            stats[m].print(scale[m]);
            failed |= opts.exact && stats[m].different != 0;
        }
    }
    return failed;
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 2 || std::string_view(argv[1]) == "--help") {
        std::cout << usage;
        return argc < 2 ? 2 : 0;
    }
    try {
        const VariableFont native(argv[1]);
        const Library lib;
        const Face ref(lib, argv[1]);
        check_face(lib, ref, native);
        const auto opts = parse(argc, argv, native.space().axes(), native.font().glyph_count());
        int major, minor, patch;
        FT_Library_Version(lib.lib, &major, &minor, &patch);
        std::cout << "FreeType=" << major << '.' << minor << '.' << patch << " sha256=" << native.font().sha256()
                  << " glyphs=" << opts.ids.size() << " positions=" << opts.locations.size()
                  << (opts.fixed ? " precision=26.6" : "") << '\n';
        return run(native, ref, opts);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
