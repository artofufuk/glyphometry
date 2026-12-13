// Differential check for the six pinned variation inventories. Build
// against FreeType or FreeType and HarfBuzz. Neither build links the
// outline reader or the extremum solver under test.
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include FT_MULTIPLE_MASTERS_H
#include <boost/json.hpp>
#include <boost/multiprecision/cpp_int.hpp>
#ifdef HB_READER
#include <hb-ot.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using R = boost::multiprecision::cpp_rational;
using Location = std::vector<FT_Fixed>; // signed 16.16, after avar
using Path = std::filesystem::path;
using Axis = std::pair<std::string, int>; // tag and direction from default
constexpr long unit = 65536;

void require(bool b, const std::string &s) {
    if (!b)
        throw std::runtime_error(s);
}
void checked(int n) { require(n == 0, "FreeType error " + std::to_string(n)); }

struct Library {
    FT_Library lib{};
    Library() { checked(FT_Init_FreeType(&lib)); }
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;
    ~Library() { FT_Done_FreeType(lib); }
};

struct Face {
    FT_Face f{};
    FT_MM_Var *vars{};
    FT_Library lib;
    explicit Face(FT_Library l, const Path &path) : lib(l) {
        checked(FT_New_Face(l, path.string().c_str(), 0, &f));
        try {
            checked(FT_Get_MM_Var(f, &vars));
        } catch (...) {
            FT_Done_Face(f);
            throw;
        }
    }
    Face(const Face &) = delete;
    Face &operator=(const Face &) = delete;
    ~Face() {
        FT_Done_MM_Var(lib, vars);
        FT_Done_Face(f);
    }
    unsigned axis(const std::string &tag) const {
        require(tag.size() == 4, "expected a four-byte axis tag");
        for (unsigned i = 0; i < vars->num_axis; ++i)
            if (FT_MAKE_TAG(tag[0], tag[1], tag[2], tag[3]) == vars->axis[i].tag)
                return i;
        throw std::runtime_error("axis missing " + tag);
    }
    void set(Location x) const {
        checked(FT_Set_Var_Blend_Coordinates(f, x.size(), x.data()));
        Location check(x.size());
        checked(FT_Get_Var_Blend_Coordinates(f, x.size(), check.data()));
        require(x == check, "coordinate changed");
    }
};

struct Table {
    std::vector<FT_Byte> bytes;
    Table(FT_Face f, FT_ULong tag) {
        FT_ULong n = 0;
        checked(FT_Load_Sfnt_Table(f, tag, 0, nullptr, &n));
        bytes.resize(n);
        checked(FT_Load_Sfnt_Table(f, tag, 0, bytes.data(), &n));
    }
    unsigned u(size_t p) const { return 256u * bytes.at(p) + bytes.at(p + 1); }
    long s(size_t p) const { return static_cast<int16_t>(u(p)); }
    size_t d(size_t p) const { return 65536u * u(p) + u(p + 2); }
};

// Scan every raw tuple header in the entire font. This deliberately
// over-partitions each individual glyph and includes component glyphs.
std::set<long> knots(const Face &face, unsigned axis, int sign) {
    Table g(face.f, FT_MAKE_TAG('g', 'v', 'a', 'r'));
    const size_t n = g.u(4), pool = g.d(8), base = g.d(16);
    require(n == face.vars->num_axis && axis < n && g.u(12) == face.f->num_glyphs, "bad inventory");
    auto pos = [&](size_t i) { return base + ((g.u(14) & 1) ? g.d(20 + 4 * i) : 2 * g.u(20 + 2 * i)); };
    std::set<long> cuts{0, sign * unit};
    for (size_t i = 0; i < g.u(12); ++i) {
        size_t p = pos(i);
        if (p == pos(i + 1))
            continue;
        unsigned count = g.u(p) & 4095;
        p += 4;
        for (unsigned k = 0; k < count; ++k) {
            const unsigned flags = g.u(p + 2);
            p += 4;
            const size_t offset = (flags & 0x8000) ? p : pool + 2 * n * (flags & 4095);
            const long peak = g.s(offset + 2 * axis);
            if (flags & 0x8000)
                p += 2 * n;
            long a = std::min(0L, peak), b = std::max(0L, peak);
            if (flags & 0x4000) {
                a = g.s(p + 2 * axis);
                b = g.s(p + 2 * n + 2 * axis);
                p += 4 * n;
            }
            if (peak == 0 || a > peak || b < peak || (a < 0 && b > 0))
                continue;
            for (auto x : {a, peak, b})
                if (sign * x > 0 && sign * x < 16384)
                    cuts.insert(4 * x);
        }
    }
    return cuts;
}

struct V {
    R x, y;
};
V midpoint(const V &p, const V &q) { return {(p.x + q.x) / 2, (p.y + q.y) / 2}; }
R squared(const V &p) { return p.x * p.x + p.y * p.y; }

// A quadratic lies in the convex hull of its three controls. Endpoints
// give a lower bound. Subdivide until the upper bound is close enough
// and the interval decides the comparison with one squared unit.
struct Bounds {
    R lower{}, upper{};
    static const R tolerance;
    void point(const V &p) {
        lower = std::max(lower, squared(p));
        upper = std::max(upper, lower);
    }
    void arc(const V &a, const V &b, const V &c, unsigned depth = 0) {
        point(a);
        point(c);
        const R high = squared(b);
        if (high <= lower)
            return;
        if (high - lower <= tolerance && !(lower <= 1 && high > 1)) {
            upper = std::max(upper, high);
            return;
        }
        require(depth < 60, "unresolved arc");
        const V d = midpoint(a, b), e = midpoint(b, c), m = midpoint(d, e);
        arc(a, d, m, depth + 1);
        arc(m, e, c, depth + 1);
    }
};
const R Bounds::tolerance(1, 1LL << 32);

struct Trace {
    std::vector<V> points;
    std::vector<unsigned> ends;
    std::vector<bool> on;
    void measure(Bounds &result) const {
        unsigned start = 0;
        for (auto end : ends) {
            require(end >= start && end < points.size(), "invalid contour");
            for (unsigned i = start; i <= end; ++i) {
                if (on[i]) {
                    if (end != start)
                        result.point(points[i]);
                    continue;
                }
                auto neighbor = [&](unsigned k) {
                    return on[k] ? points[k] : midpoint(points[k], points[i]);
                };
                result.arc(neighbor(i == start ? end : i - 1), points[i], neighbor(i == end ? start : i + 1));
            }
            start = end + 1;
        }
    }
};

#if defined(HB_READER)
constexpr auto precision = "binary32";
// Keep the exact value of each drawing callback float. There is no
// epsilon in the threshold decision.
struct Reader {
    hb_font_t *font;
    hb_draw_funcs_t *callbacks;
    Reader(const Face &ref, const Path &path, const boost::json::object &query) {
        require(!query.contains("ppem_scale"), "unexpected ppem scale");
        auto *blob = hb_blob_create_from_file_or_fail(path.string().c_str());
        require(blob != nullptr, "cannot open font");
        auto *face = hb_face_create(blob, 0);
        hb_blob_destroy(blob);
        font = hb_font_create(face);
        hb_face_destroy(face);
        hb_ot_font_set_funcs(font);
        const int n = ref.f->units_per_EM;
        hb_font_set_scale(font, n, n);
        callbacks = hb_draw_funcs_create();
        hb_draw_funcs_set_move_to_func(callbacks, move, nullptr, nullptr);
        hb_draw_funcs_set_line_to_func(callbacks, move, nullptr, nullptr);
        hb_draw_funcs_set_quadratic_to_func(callbacks, quadratic, nullptr, nullptr);
        hb_draw_funcs_set_close_path_func(callbacks, close, nullptr, nullptr);
    }
    Reader(const Reader &) = delete;
    Reader &operator=(const Reader &) = delete;
    ~Reader() {
        hb_draw_funcs_destroy(callbacks);
        hb_font_destroy(font);
    }
    static void move(hb_draw_funcs_t *, void *data, hb_draw_state_t *, float x, float y, void *) {
        Trace &t = *static_cast<Trace *>(data);
        t.points.push_back({R(x), R(y)});
        t.on.push_back(true);
    }
    static void quadratic(hb_draw_funcs_t *, void *data, hb_draw_state_t *, float x, float y, float a,
                          float b, void *) {
        Trace &t = *static_cast<Trace *>(data);
        t.points.push_back({R(x), R(y)});
        t.on.push_back(false);
        t.points.push_back({R(a), R(b)});
        t.on.push_back(true);
    }
    static void close(hb_draw_funcs_t *, void *data, hb_draw_state_t *, void *) {
        Trace &t = *static_cast<Trace *>(data);
        t.ends.push_back(t.points.size() - 1);
    }
    Trace read(unsigned id, const Location &x) const {
        Trace t;
        std::vector<int> coords;
        for (auto v : x)
            coords.push_back(static_cast<int>(v / 4));
        hb_font_set_var_coords_normalized(font, coords.data(), coords.size());
        require(hb_font_draw_glyph_or_fail(font, id, callbacks, &t), "unable to draw glyph");
        require(t.ends.empty() ? t.points.empty() : t.ends.back() + 1 == t.points.size(), "path left open");
        return t;
    }
};
#else
constexpr auto precision = "26.6";
struct Reader {
    const Face &face;
    unsigned scale;
    Reader(const Face &ref, const Path &, const boost::json::object &query)
        : face(ref), scale(query.at("ppem_scale").to_number<unsigned>()) {
        require(scale && face.f->units_per_EM && scale <= 65535u / face.f->units_per_EM, "bad ppem scale");
        const auto ppem = scale * face.f->units_per_EM;
        checked(FT_Set_Pixel_Sizes(face.f, ppem, ppem));
        std::cout << " ppem_scale=" << scale;
    }
    Trace read(unsigned id, const Location &x) const {
        face.set(x);
        checked(FT_Load_Glyph(face.f, id, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_IGNORE_TRANSFORM));
        const auto &o = face.f->glyph->outline;
        Trace t;
        for (int j = 0; j < o.n_contours; ++j)
            t.ends.push_back(o.contours[j]);
        for (int j = 0; j < o.n_points; ++j) {
            const int tag = FT_CURVE_TAG(o.tags[j]);
            require(tag == FT_CURVE_TAG_ON || tag == FT_CURVE_TAG_CONIC, "not quadratic");
            t.points.push_back({R(o.points[j].x, 64 * scale), R(o.points[j].y, 64 * scale)});
            t.on.push_back(tag == FT_CURVE_TAG_ON);
        }
        return t;
    }
};
#endif

struct Grid {
    std::vector<Location> vertices, corners;
    std::vector<std::vector<R>> weights;
    Grid(const Face &face, const std::vector<Axis> &axes, const boost::json::object &extra) {
        std::vector<unsigned> index;
        std::vector<Location> all(1, Location(face.vars->num_axis));
        std::size_t interior_axes = 0;
        for (const auto &[tag, sign] : axes) {
            auto k = face.axis(tag);
            index.push_back(k);
            const auto nodes = knots(face, k, sign);
            if (nodes.size() > 2) {
                ++interior_axes;
                std::set<R> requested;
                for (const auto &x : extra.at(tag).as_array())
                    requested.emplace(x.as_string().c_str());
                require(requested.size() == nodes.size() - 2, "wrong number of interior knots");
                for (const auto x : nodes)
                    if (x && std::abs(x) != unit)
                        require(requested.contains(R(x, unit)), "incorrect interior knot");
            }
            std::cout << " " << tag << "={";
            require(nodes.size() <= 4096 / all.size(), "grid too large");
            std::vector<Location> next;
            for (auto node : nodes) {
                std::cout << R(node, unit) << " ";
                for (auto x : all) {
                    x[k] = node;
                    next.push_back(std::move(x));
                }
            }
            std::cout << "}";
            all = std::move(next);
        }
        require(interior_axes == extra.size(), "unexpected extra axis");
        for (const auto &v : all) {
            bool corner = true;
            for (unsigned k : index)
                if (v[k] != 0 && std::abs(v[k]) != unit)
                    corner = false;
            (corner ? corners : vertices).push_back(v);
        }
        for (const auto &v : vertices) {
            std::vector<R> products;
            R sum = 0;
            for (const auto &c : corners) {
                R w = 1;
                for (auto k : index) {
                    const R t(std::abs(v[k]), unit);
                    w *= c[k] ? t : R(1 - t);
                }
                products.push_back(w);
                sum += w;
            }
            require(sum == 1, "invalid corner weights");
            weights.push_back(std::move(products));
        }
    }
    Bounds measure(const Reader &reader, unsigned gid) const {
        Bounds answer;
        if (vertices.empty())
            return answer;
        std::vector<Trace> bases;
        for (const auto &c : corners)
            bases.push_back(reader.read(gid, c));
        for (size_t n = 0; n < vertices.size(); ++n) {
            auto actual = reader.read(gid, vertices[n]);
            for (size_t i = 0; i < bases.size(); ++i) {
                const auto &base = bases[i];
                const R &weight = weights[n][i];
                if (weight == 0)
                    continue;
                require(base.ends == actual.ends && base.on == actual.on && base.points.size() == actual.points.size(),
                        "topology changed");
                for (size_t j = 0; j < actual.points.size(); ++j) {
                    actual.points[j].x -= weight * base.points[j].x;
                    actual.points[j].y -= weight * base.points[j].y;
                }
            }
            actual.measure(answer);
        }
        require(answer.upper - answer.lower <= Bounds::tolerance, "loose enclosure");
        require(answer.lower > 1 || answer.upper <= 1, "threshold straddled");
        return answer;
    }
};

R rational(const boost::json::value &v) { return R(v.as_string().c_str()); }

std::vector<Axis> axes_for(const Face &face, const boost::json::object &query) {
    require(query.at("outline_precision").as_string() == precision, "wrong precision");
    require(query.at("at").as_object().empty(), "expected default fixed axes");
    std::vector<Axis> axes;
    for (const auto &entry : query.at("ranges").as_object()) {
        const std::string tag(entry.key());
        const auto &a = face.vars->axis[face.axis(tag)];
        const auto &bounds = entry.value().as_array();
        require(bounds.size() == 2, "bad axis range");
        const auto lo = rational(bounds[0]), hi = rational(bounds[1]);
        require(lo < hi, "empty range");
        if (lo == R(a.minimum, unit) && hi == R(a.def, unit))
            axes.emplace_back(tag, -1);
        else if (lo == R(a.def, unit) && hi == R(a.maximum, unit))
            axes.emplace_back(tag, 1);
        else
            throw std::runtime_error("expected a default-to-extreme range");
    }
    require(!axes.empty(), "missing axis");
    return axes;
}

#ifndef HB_READER
// Replay default-to-extreme reports independently. Traverse FreeType's
// cyclic point lists directly. For a quadratic (a,b,c) the quartic
// squared norm has Bernstein coefficients aa, ab, (ac+2bb)/3, bc, cc.
// A coefficient test can discard an arc. All remaining arcs use the
// rational subdivision above, without finding stationary points.
struct TickReplay {
    using I = std::int64_t;
    struct P {
        I x, y;
        I dot(P q) const { return x * q.x + y * q.y; }
        P plus(P q) const { return {x + q.x, y + q.y}; }
    };
    static constexpr int steps = 16384;
    const Reader &reader;
    unsigned axis;
    int first;
    I divisor;
    TickReplay(const Reader &source, const std::vector<Axis> &axes)
        : reader(source), axis(source.face.axis(axes.front().first)), first(axes.front().second > 0 ? 0 : -steps),
          divisor(2LL * steps * 64 * source.scale) {
        require(axes.size() == 1, "expected one axis for lattice replay");
    }

    void witness(const boost::json::value &item, const std::vector<P> &d, const std::vector<unsigned> &ends,
                 const std::vector<int> &tags) const {
        const auto &loc = item.at("location");
        const auto contour = loc.at("contour").to_number<unsigned>();
        const auto segment = loc.at("segment").to_number<unsigned>();
        const auto &t = loc.at("t").as_array();
        const auto l = rational(t.at(0)), h = rational(t.at(1));
        require(t.size() == 2 && l >= 0 && l <= h && h <= 1, "invalid witness interval");

        // Each off-curve control defines one arc. Each consecutive pair
        // of on-curve points defines one line, including the closing edge.
        unsigned first_point = 0, path = 0;
        for (const auto last : ends) {
            const auto start = first_point;
            first_point = last + 1;
            if (start == last && tags[start] == FT_CURVE_TAG_ON)
                continue;
            if (path++ != contour)
                continue;
            unsigned edge = 0;
            for (unsigned j = start; j <= last; ++j) {
                const unsigned i = tags[start] == FT_CURVE_TAG_ON ? (j == last ? start : j + 1) : j;
                const auto prev = i == start ? last : i - 1;
                const auto next = i == last ? start : i + 1;
                const bool line = tags[i] == FT_CURVE_TAG_ON;
                if ((line && tags[prev] != FT_CURVE_TAG_ON) || edge++ != segment)
                    continue;
                const auto point = [&](unsigned k) -> V {
                    return {R(2 * d[k].x, divisor), R(2 * d[k].y, divisor)};
                };
                const auto endpoint = [&](unsigned k) {
                    return tags[k] == FT_CURVE_TAG_ON ? point(k) : midpoint(point(k), point(i));
                };
                const auto a = endpoint(prev), c = line ? point(i) : endpoint(next);
                const auto b = line ? midpoint(a, c) : point(i);
                const auto lerp = [](const V &x, const V &y, const R &u) -> V {
                    return {x.x + u * (y.x - x.x), x.y + u * (y.y - x.y)};
                };
                const auto blossom = [&](const R &u, const R &v) {
                    return lerp(lerp(a, b, u), lerp(b, c, u), v);
                };
                Bounds local;
                local.arc(blossom(l, l), blossom(l, h), blossom(h, h));
                require(local.upper >= rational(item.at("peak_squared").at(0)), "witness misses reported lower bound");
                if (item.at("relation").as_string() == "above")
                    require(local.lower > 1, "witness fails to cross threshold");
                return;
            }
        }
        throw std::runtime_error("witness segment missing");
    }

    Bounds measure(unsigned gid, const boost::json::value &item) const {
        const auto &location = item.at("location");
        const auto &face = reader.face;
        Location coords(face.vars->num_axis);
        const auto load = [&](int k) -> const FT_Outline & {
            coords[axis] = (first + k) * 4;
            face.set(coords);
            checked(FT_Load_Glyph(face.f, gid, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_IGNORE_TRANSFORM));
            return face.f->glyph->outline;
        };
        const auto &shape = load(0);
        std::vector<unsigned> ends;
        std::vector<int> tags;
        for (int i = 0; i < shape.n_contours; ++i)
            ends.push_back(shape.contours[i]);
        for (int i = 0; i < shape.n_points; ++i) {
            tags.push_back(FT_CURVE_TAG(shape.tags[i]));
            require(tags.back() == FT_CURVE_TAG_ON || tags.back() == FT_CURVE_TAG_CONIC, "unexpected outline tag");
        }
        const auto copy = [&](const FT_Outline &o, std::vector<P> &points) {
            if (static_cast<std::size_t>(o.n_points) != tags.size() || static_cast<std::size_t>(o.n_contours) != ends.size())
                throw std::runtime_error("inventory changed");
            for (std::size_t i = 0; i < ends.size(); ++i)
                if (static_cast<unsigned>(o.contours[i]) != ends[i])
                    throw std::runtime_error("contour changed");
            for (std::size_t i = 0; i < points.size(); ++i) {
                const auto p = o.points[i];
                if (FT_CURVE_TAG(o.tags[i]) != tags[i] || p.x < -2147483647 || p.x > 2147483647 ||
                    p.y < -2147483647 || p.y > 2147483647)
                    throw std::runtime_error("invalid stored point");
                points[i] = {p.x, p.y};
            }
        };
        std::vector<P> start(tags.size()), end(tags.size()), d(tags.size());
        copy(shape, start);
        copy(load(steps), end);
        Bounds answer;
        I floor = 0;
        const auto rational_point = [&](P p) -> V { return {R(p.x, divisor), R(p.y, divisor)}; };
        const auto sample = [&](int k) {
            copy(load(k), d);
            bool small = true;
            for (std::size_t i = 0; i < d.size(); ++i) {
                auto &p = d[i];
                p = {steps * (p.x - start[i].x) + k * (start[i].x - end[i].x),
                     steps * (p.y - start[i].y) + k * (start[i].y - end[i].y)};
                small &= std::abs(p.x) < (1LL << 29) && std::abs(p.y) < (1LL << 29);
            }
            bool changed = false;
            unsigned begin = 0;
            for (const auto last : ends) {
                for (unsigned i = begin; i <= last; ++i) {
                    const auto b = d[i].plus(d[i]);
                    if (tags[i] == FT_CURVE_TAG_ON) {
                        if (last != begin && (!small || b.dot(b) > floor)) {
                            answer.point(rational_point(b));
                            changed = true;
                        }
                        continue;
                    }
                    const auto neighbor = [&](unsigned j) {
                        return d[j].plus(tags[j] == FT_CURVE_TAG_ON ? d[j] : d[i]);
                    };
                    const auto a = neighbor(i == begin ? last : i - 1);
                    const auto c = neighbor(i == last ? begin : i + 1);
                    if (small && a.dot(a) <= floor && c.dot(c) <= floor && a.dot(b) <= floor &&
                        b.dot(c) <= floor && a.dot(c) + 2 * b.dot(b) <= 3 * floor)
                        continue;
                    answer.arc(rational_point(a), rational_point(b), rational_point(c));
                    changed = true;
                }
                begin = last + 1;
            }
            if (changed) {
                const R scaled = answer.lower * divisor * divisor;
                floor = std::min(scaled, R(1LL << 61)).convert_to<I>();
            }
        };
        // Visit the claimed position first for pruning. Its value is
        // recomputed from FreeType. All other ticks are still checked.
        int seed = 0;
        if (!location.is_null()) {
            const auto &a = face.vars->axis[axis];
            std::string tag;
            for (int shift : {24, 16, 8, 0})
                tag.push_back(static_cast<char>((a.tag >> shift) & 255));
            const R k = rational(location.at("normalized").at(tag)) * steps - first;
            require(k > 0 && k < steps && denominator(k) == 1, "witness off grid");
            seed = k.convert_to<int>();
            sample(seed);
            witness(item, d, ends, tags);
        } else {
            require(rational(item.at("peak_squared").at(1)) == 0, "missing witness");
        }
        for (int k = 1; k < steps; ++k)
            if (k != seed)
                sample(k);
        require(answer.upper - answer.lower <= Bounds::tolerance, "loose lattice enclosure");
        require(answer.lower > 1 || answer.upper <= 1, "lattice threshold straddled");
        return answer;
    }
};
#endif

int inspect(const Path &font, const Path &report, const std::string &digest) {
    Library library;
    Face face(library.lib, font);
    std::ifstream input(report);
    const auto row = [&]() {
        std::string line;
        require(bool(std::getline(input, line)), "missing inventory row");
        auto parsed = boost::json::parse(line);
        require(parsed.at("sha256").as_string() == digest && rational(parsed.at("threshold")) == 1,
                "wrong font or threshold");
        return parsed;
    };
    auto item = row();
    const auto query = item.at("query").as_object();
    std::cout << report.filename() << " precision=" << precision;
    Reader reader(face, font, query);
    const auto axes = axes_for(face, query);
    const bool lattice = item.at("schema").as_string() == "glyphometry.lattice-deviation/1";
    std::optional<Grid> grid;
    if (lattice) {
        require(query.at("ticks_per_unit").to_number<int>() == 16384 && std::string(precision) == "26.6",
                "wrong lattice format");
    } else {
        grid.emplace(face, axes, query.at("additional_normalized_knots").as_object());
    }
    const auto vertices = lattice ? 16385u : grid->corners.size() + grid->vertices.size();
    const auto schema = lattice ? "glyphometry.lattice-deviation/1" : "glyphometry.sampled-deviation/1";
    const auto summary = lattice ? "glyphometry.lattice-deviation-summary/1" : "glyphometry.sampled-deviation-summary/1";
    const auto count = static_cast<unsigned>(face.f->num_glyphs);
    unsigned above = 0, reported = 0, conflicts = 0, disjoint = 0;
    for (unsigned id = 0; id < count; ++id) {
        require(item.at("schema").as_string() == schema &&
                    item.at("gid").to_number<unsigned>() == id && item.at("query") == query &&
                    item.at("units_per_em").to_number<unsigned>() == face.f->units_per_EM &&
                    item.at("vertices").to_number<std::size_t>() == vertices &&
                    (!lattice || item.at("cells").to_number<unsigned>() == 16384),
                "inconsistent inventory row");
        const auto &peak = item.at("peak_squared").as_array();
        const R lo = rational(peak.at(0)), hi = rational(peak.at(1));
        require(lo >= 0 && hi >= lo && hi - lo <= R(1, 1 << 20), "bad peak bounds");
        const auto &label = item.at("relation").as_string();
        require((label == "above" && lo >= 1 && hi > 1) || (label == "equal" && lo == 1 && hi == 1) ||
                    (label == "below" && hi <= 1 && lo < 1), "inconsistent threshold comparison");
        const auto check = [&] {
#ifndef HB_READER
            if (lattice)
                return TickReplay(reader, axes).measure(id, item);
#endif
            return grid.value().measure(reader, id);
        }();
        const bool mismatch = (check.lower > 1) != (label == "above");
        const bool apart = check.upper < lo || hi < check.lower;
        if (mismatch || apart)
            std::cerr << "gid " << id << " reference [" << check.lower << ", " << check.upper
                      << "] report [" << lo << ", " << hi << "]\n";
        above += check.lower > 1;
        reported += label == "above";
        conflicts += mismatch;
        disjoint += apart;
        item = row();
    }
    require(item.at("schema").as_string() == summary &&
                item.at("query") == query && item.at("glyphs").to_number<unsigned>() == count &&
                item.at("above").to_number<unsigned>() == reported && input.peek() == std::ifstream::traits_type::eof(),
            "invalid inventory summary");
    std::cout << " glyphs=" << count << " above=" << above << " decision_differences=" << conflicts
              << " disjoint_peak_bounds=" << disjoint << '\n';
    return conflicts || disjoint ? 1 : 0;
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 4) {
        std::cerr << "expected FONT REPORT.jsonl FONT_SHA256\n";
        return 2;
    }
    try {
        return inspect(argv[1], argv[2], argv[3]);
    } catch (const std::exception &e) {
        std::cerr << "sample comparison failed: " << e.what() << '\n';
        return 2;
    }
}
