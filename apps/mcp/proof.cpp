#include "proof.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace glyphometry::mcp {
namespace {

constexpr std::size_t kMinScalars = 1, kMaxScalars = 96;
constexpr unsigned kMinPpem = 12, kMaxPpem = 192;
constexpr std::size_t kMaxLetters = 65536, kMaxKerningPairs = 262144;
constexpr std::size_t kMaxUniqueSegments = 16384, kMaxTotalSegments = 32768;
constexpr std::size_t kMaxGlyphEdges = 65536, kMaxTotalEdges = 500000;
constexpr std::size_t kMaxCrossings = 4000000, kMaxCoordBits = 4096;
constexpr std::size_t kMaxSvgBytes = 2 * 1024 * 1024, kMaxPngBytes = 1024 * 1024;
constexpr int kMaxDim = 2048, kMaxSubdivDepth = 10;
constexpr std::int64_t kMaxPixels = 500000;
constexpr double kFlatTol = 0.125;

void check_stop(const std::stop_token &stop) {
    if (stop.stop_requested()) throw std::runtime_error("proof cancelled");
}

bool valid_scalar(std::uint32_t s) { return s <= 0x10FFFFu && (s < 0xD800u || s > 0xDFFFu); }

double checked_coord(const Rational &r) {
    if (r < -32768 || r > 32768) throw std::invalid_argument("coordinate out of range");
    boost::multiprecision::cpp_int n = boost::multiprecision::numerator(r);
    if (n == 0) return 0.0;
    boost::multiprecision::cpp_int d = boost::multiprecision::denominator(r);
    const bool neg = n < 0;
    if (neg) n = -n;
    const std::size_t nb = boost::multiprecision::msb(n), db = boost::multiprecision::msb(d);
    if (nb > kMaxCoordBits || db > kMaxCoordBits) throw std::invalid_argument("coordinate bit limit exceeded");
    if (const std::size_t hi = std::max(nb, db); hi > 900) {
        const auto sh = static_cast<unsigned>(hi - 900);
        n >>= sh;
        d >>= sh;
    }
    const double val = n.convert_to<double>() / d.convert_to<double>();
    if (!std::isfinite(val)) throw std::invalid_argument("non-finite coordinate");
    return neg ? -val : val;
}

struct Vec2 { double x{}, y{}; };
struct Seg2 { std::array<Vec2, 4> p{}; std::uint8_t n{}; };
struct Edge { double ymin{}, ymax{}, x_at_ymin{}, dx_dy{}; int dir{}; };

struct GlyphData {
    std::vector<std::vector<Seg2>> contours;
    std::vector<Edge> edges;
    std::size_t seg_count{};
    bool has_ink{};
    double min_x{}, max_x{}, min_y{}, max_y{}, max_edge_y{};
};

void expand_quad_1d(double p0, double p1, double p2, double &lo, double &hi) {
    const double a = p0 - 2.0 * p1 + p2;
    if (std::abs(a) <= 1e-12) return;
    if (const double t = (p0 - p1) / a; t > 0.0 && t < 1.0) {
        const double u = 1.0 - t, v = u * u * p0 + 2.0 * u * t * p1 + t * t * p2;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
}

void expand_cubic_1d(double p0, double p1, double p2, double p3, double &lo, double &hi) {
    const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3, b = p0 - 2.0 * p1 + p2, c = p1 - p0;
    auto eval = [&](double t) {
        if (t <= 0.0 || t >= 1.0) return;
        const double u = 1.0 - t;
        const double v = u * u * u * p0 + 3.0 * u * u * t * p1 + 3.0 * u * t * t * p2 + t * t * t * p3;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    };
    if (std::abs(a) <= 1e-12) {
        if (std::abs(b) > 1e-12) eval(-c / (2.0 * b));
        return;
    }
    if (const double disc = b * b - a * c; disc >= 0.0) {
        const double sd = std::sqrt(disc);
        eval((-b - sd) / a);
        eval((-b + sd) / a);
    }
}

void expand_seg_bbox(const Seg2 &s, bool &has_ink, double &min_x, double &max_x, double &min_y, double &max_y) {
    auto add_pt = [&](Vec2 v) {
        if (!has_ink) {
            min_x = max_x = v.x; min_y = max_y = v.y; has_ink = true;
        } else {
            min_x = std::min(min_x, v.x); max_x = std::max(max_x, v.x);
            min_y = std::min(min_y, v.y); max_y = std::max(max_y, v.y);
        }
    };
    add_pt(s.p[0]);
    add_pt(s.p[s.n - 1]);
    if (s.n == 3) {
        expand_quad_1d(s.p[0].x, s.p[1].x, s.p[2].x, min_x, max_x);
        expand_quad_1d(s.p[0].y, s.p[1].y, s.p[2].y, min_y, max_y);
    } else if (s.n == 4) {
        expand_cubic_1d(s.p[0].x, s.p[1].x, s.p[2].x, s.p[3].x, min_x, max_x);
        expand_cubic_1d(s.p[0].y, s.p[1].y, s.p[2].y, s.p[3].y, min_y, max_y);
    }
}

Vec2 mid_pt(Vec2 a, Vec2 b) { return {0.5 * (a.x + b.x), 0.5 * (a.y + b.y)}; }

void add_edge(std::vector<Edge> &edges, Vec2 a, Vec2 b) {
    if (a.y == b.y) return;
    if (edges.size() >= kMaxGlyphEdges) throw std::runtime_error("flattened edge limit exceeded");
    if (b.y > a.y) edges.push_back({a.y, b.y, a.x, (b.x - a.x) / (b.y - a.y), 1});
    else edges.push_back({b.y, a.y, b.x, (a.x - b.x) / (a.y - b.y), -1});
}

void flatten_quad(std::vector<Edge> &edges, Vec2 p0, Vec2 p1, Vec2 p2, int depth) {
    const double dx = p0.x - 2.0 * p1.x + p2.x, dy = p0.y - 2.0 * p1.y + p2.y;
    constexpr double kLim2 = (4.0 * kFlatTol) * (4.0 * kFlatTol);
    if (depth >= kMaxSubdivDepth || dx * dx + dy * dy <= kLim2) { add_edge(edges, p0, p2); return; }
    const Vec2 q0 = mid_pt(p0, p1), q1 = mid_pt(p1, p2), m = mid_pt(q0, q1);
    flatten_quad(edges, p0, q0, m, depth + 1);
    flatten_quad(edges, m, q1, p2, depth + 1);
}

void flatten_cubic(std::vector<Edge> &edges, Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, int depth) {
    const double ux = 3.0 * p1.x - 2.0 * p0.x - p3.x, uy = 3.0 * p1.y - 2.0 * p0.y - p3.y;
    const double vx = 3.0 * p2.x - p0.x - 2.0 * p3.x, vy = 3.0 * p2.y - p0.y - 2.0 * p3.y;
    constexpr double kLim2 = (4.0 * kFlatTol) * (4.0 * kFlatTol);
    if (depth >= kMaxSubdivDepth || std::max(ux * ux + uy * uy, vx * vx + vy * vy) <= kLim2) {
        add_edge(edges, p0, p3);
        return;
    }
    const Vec2 p01 = mid_pt(p0, p1), p12 = mid_pt(p1, p2), p23 = mid_pt(p2, p3);
    const Vec2 p012 = mid_pt(p01, p12), p123 = mid_pt(p12, p23), m = mid_pt(p012, p123);
    flatten_cubic(edges, p0, p01, p012, m, depth + 1);
    flatten_cubic(edges, m, p123, p23, p3, depth + 1);
}

void rasterize_glyph(const GlyphData &g, double tx, double scale, int w, int h, std::vector<float> &canvas,
                     std::size_t &crossings_used, const std::stop_token &stop) {
    if (g.edges.empty()) return;
    const int x_lo = std::clamp(static_cast<int>(std::floor(g.min_x * scale + tx)) - 1, 0, w - 1);
    const int x_hi = std::clamp(static_cast<int>(std::ceil(g.max_x * scale + tx)) + 1, 0, w - 1);
    const int y_lo = std::clamp(static_cast<int>(std::floor(g.edges.front().ymin)), 0, h - 1);
    const int y_hi = std::clamp(static_cast<int>(std::floor(g.max_edge_y)), 0, h - 1);
    if (x_lo > x_hi || y_lo > y_hi) return;

    constexpr int kSubY = 8;
    constexpr double kInvSubY = 1.0 / static_cast<double>(kSubY);
    std::vector<double> row_cov(static_cast<std::size_t>(x_hi - x_lo + 1), 0.0);
    std::vector<std::size_t> active;
    std::vector<std::pair<double, int>> xings;
    std::size_t next_e = 0;

    for (int py = y_lo; py <= y_hi; ++py) {
        if ((py & 15) == 0) check_stop(stop);
        std::fill(row_cov.begin(), row_cov.end(), 0.0);
        for (int s = 0; s < kSubY; ++s) {
            const double y = static_cast<double>(py) + (static_cast<double>(s) + 0.5) * kInvSubY;
            while (next_e < g.edges.size() && g.edges[next_e].ymin <= y) {
                if (g.edges[next_e].ymax > y) active.push_back(next_e);
                ++next_e;
            }
            xings.clear();
            std::size_t keep = 0;
            for (std::size_t idx : active) {
                const Edge &e = g.edges[idx];
                if (e.ymax <= y) continue;
                active[keep++] = idx;
                xings.emplace_back(tx + e.x_at_ymin + (y - e.ymin) * e.dx_dy, e.dir);
            }
            active.resize(keep);
            if (xings.empty()) continue;
            crossings_used += xings.size();
            if (crossings_used > kMaxCrossings) throw std::runtime_error("raster complexity limit exceeded");
            std::sort(xings.begin(), xings.end(), [](const auto &a, const auto &b) { return a.first < b.first; });

            int winding = 0;
            double span_x = 0.0;
            for (const auto &[cx, dir] : xings) {
                const int prev = winding;
                winding += dir;
                if (prev == 0 && winding != 0) {
                    span_x = cx;
                } else if (prev != 0 && winding == 0) {
                    const double xa = std::clamp(span_x, static_cast<double>(x_lo), static_cast<double>(x_hi + 1));
                    const double xb = std::clamp(cx, static_cast<double>(x_lo), static_cast<double>(x_hi + 1));
                    if (xb <= xa) continue;
                    const int i0 = static_cast<int>(std::floor(xa)), i1 = static_cast<int>(std::floor(xb));
                    if (i0 == i1) {
                        if (i0 >= x_lo && i0 <= x_hi) row_cov[static_cast<std::size_t>(i0 - x_lo)] += (xb - xa) * kInvSubY;
                    } else {
                        if (i0 >= x_lo && i0 <= x_hi) row_cov[static_cast<std::size_t>(i0 - x_lo)] += (static_cast<double>(i0 + 1) - xa) * kInvSubY;
                        for (int px = std::max(x_lo, i0 + 1), lim = std::min(x_hi, i1 - 1); px <= lim; ++px) {
                            row_cov[static_cast<std::size_t>(px - x_lo)] += kInvSubY;
                        }
                        if (i1 >= x_lo && i1 <= x_hi) row_cov[static_cast<std::size_t>(i1 - x_lo)] += (xb - static_cast<double>(i1)) * kInvSubY;
                    }
                }
            }
        }
        const std::size_t row_off = static_cast<std::size_t>(py) * static_cast<std::size_t>(w);
        for (int px = x_lo; px <= x_hi; ++px) {
            if (const double a = row_cov[static_cast<std::size_t>(px - x_lo)]; a > 0.0) {
                canvas[row_off + static_cast<std::size_t>(px)] *= static_cast<float>(1.0 - std::min(a, 1.0));
            }
        }
    }
}

void append_i64(std::string &out, std::int64_t v) {
    char buf[32];
    if (const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v); ec == std::errc{}) {
        out.append(buf, static_cast<std::size_t>(ptr - buf));
    }
}

void append_num(std::string &out, double v) {
    std::int64_t s = static_cast<std::int64_t>(std::llround(v * 1000.0));
    if (s == 0) { out.push_back('0'); return; }
    if (s < 0) { out.push_back('-'); s = -s; }
    append_i64(out, s / 1000);
    if (const std::int64_t f = s % 1000; f != 0) {
        out.push_back('.');
        const char d[3] = {static_cast<char>('0' + f / 100), static_cast<char>('0' + (f / 10) % 10),
                           static_cast<char>('0' + f % 10)};
        std::size_t len = 3;
        while (len > 0 && d[len - 1] == '0') --len;
        out.append(d, len);
    }
}

void append_pt(std::string &out, double x, double y) { append_num(out, x); out.push_back(' '); append_num(out, y); }

constexpr std::array<std::uint32_t, 256> make_crc_table() {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        t[i] = c;
    }
    return t;
}
constexpr auto kCrcTable = make_crc_table();

std::uint32_t crc_update(std::uint32_t crc, const std::uint8_t *data, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) crc = kCrcTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return crc;
}

void append_be32(std::vector<std::uint8_t> &out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void append_chunk(std::vector<std::uint8_t> &out, const char (&type)[5], const std::uint8_t *data, std::size_t n) {
    append_be32(out, static_cast<std::uint32_t>(n));
    const std::uint8_t t[4] = {static_cast<std::uint8_t>(type[0]), static_cast<std::uint8_t>(type[1]),
                               static_cast<std::uint8_t>(type[2]), static_cast<std::uint8_t>(type[3])};
    out.insert(out.end(), t, t + 4);
    if (n > 0) out.insert(out.end(), data, data + n);
    append_be32(out, crc_update(crc_update(0xFFFFFFFFu, t, 4), data, n) ^ 0xFFFFFFFFu);
}

std::vector<std::uint8_t> encode_png(int w, int h, const std::vector<float> &canvas, const std::stop_token &stop) {
    const auto uw = static_cast<std::size_t>(w), uh = static_cast<std::size_t>(h);
    std::vector<std::uint8_t> raw;
    raw.reserve(uh * (uw + 1));
    std::uint32_t s1 = 1, s2 = 0;
    auto push_raw = [&](std::uint8_t b) { raw.push_back(b); s1 = (s1 + b) % 65521u; s2 = (s2 + s1) % 65521u; };
    for (std::size_t y = 0; y < uh; ++y) {
        if ((y & 31u) == 0u) check_stop(stop);
        push_raw(0u);
        for (std::size_t x = 0, row = y * uw; x < uw; ++x) {
            push_raw(static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(canvas[row + x] * 255.0f)), 0, 255)));
        }
    }

    std::vector<std::uint8_t> zdata;
    zdata.reserve(raw.size() + 6 + (raw.size() / 65535u + 1u) * 5u);
    zdata.push_back(0x78u);
    zdata.push_back(0x01u);
    for (std::size_t pos = 0; pos < raw.size();) {
        check_stop(stop);
        const std::size_t chunk = std::min<std::size_t>(65535u, raw.size() - pos);
        const auto len = static_cast<std::uint16_t>(chunk), nlen = static_cast<std::uint16_t>(~len);
        zdata.push_back(pos + chunk == raw.size() ? 0x01u : 0x00u);
        zdata.push_back(static_cast<std::uint8_t>(len & 0xFFu));
        zdata.push_back(static_cast<std::uint8_t>((len >> 8) & 0xFFu));
        zdata.push_back(static_cast<std::uint8_t>(nlen & 0xFFu));
        zdata.push_back(static_cast<std::uint8_t>((nlen >> 8) & 0xFFu));
        zdata.insert(zdata.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                     raw.begin() + static_cast<std::ptrdiff_t>(pos + chunk));
        pos += chunk;
    }
    append_be32(zdata, (s2 << 16) | s1);

    std::vector<std::uint8_t> png;
    png.reserve(zdata.size() + 64u);
    constexpr std::uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    constexpr std::uint8_t kIhdrTail[5] = {8, 0, 0, 0, 0};
    png.insert(png.end(), kSig, kSig + 8);
    std::vector<std::uint8_t> ihdr;
    ihdr.reserve(13);
    append_be32(ihdr, static_cast<std::uint32_t>(w));
    append_be32(ihdr, static_cast<std::uint32_t>(h));
    ihdr.insert(ihdr.end(), kIhdrTail, kIhdrTail + 5);
    append_chunk(png, "IHDR", ihdr.data(), ihdr.size());
    append_chunk(png, "IDAT", zdata.data(), zdata.size());
    append_chunk(png, "IEND", nullptr, 0);
    if (png.size() > kMaxPngBytes) throw std::runtime_error("png size limit exceeded");
    return png;
}

} // namespace

Proof proof(const FontDesign &design, std::span<const std::uint32_t> scalars, unsigned ppem, bool guides,
            std::stop_token stop) {
    check_stop(stop);
    if (scalars.size() < kMinScalars || scalars.size() > kMaxScalars) throw std::invalid_argument("scalars count must be in 1..96");
    if (ppem < kMinPpem || ppem > kMaxPpem) throw std::invalid_argument("ppem must be in 12..192");
    if (design.options.units_per_em == 0 || design.options.units_per_em > 32768u) throw std::invalid_argument("invalid units_per_em");
    if (design.options.ascent <= design.options.descent || design.options.ascent < -32768 ||
        design.options.ascent > 32768 || design.options.descent < -32768 || design.options.descent > 32768) {
        throw std::invalid_argument("invalid vertical metrics");
    }
    if (design.letters.size() > kMaxLetters || design.kerning.size() > kMaxKerningPairs) {
        throw std::runtime_error("design table size limit exceeded");
    }

    std::unordered_map<std::uint32_t, const Letter *> letter_map;
    letter_map.reserve(design.letters.size());
    for (std::size_t i = 0; i < design.letters.size(); ++i) {
        if ((i & 255u) == 0u) check_stop(stop);
        const Letter &l = design.letters[i];
        if (!valid_scalar(l.scalar)) throw std::invalid_argument("invalid letter scalar");
        if (l.advance > 65535u) throw std::invalid_argument("advance out of uint16 range");
        if (!letter_map.emplace(l.scalar, &l).second) throw std::invalid_argument("duplicate letter scalar");
    }

    std::unordered_map<std::uint64_t, int> kern_map;
    kern_map.reserve(design.kerning.size());
    for (std::size_t i = 0; i < design.kerning.size(); ++i) {
        if ((i & 255u) == 0u) check_stop(stop);
        const KerningPair &kp = design.kerning[i];
        if (!valid_scalar(kp.left) || !valid_scalar(kp.right)) throw std::invalid_argument("invalid kerning scalar");
        if (kp.adjustment < -32768 || kp.adjustment > 32767) throw std::invalid_argument("kerning out of int16 range");
        if (!kern_map.emplace((static_cast<std::uint64_t>(kp.left) << 32) | kp.right, kp.adjustment).second) {
            throw std::invalid_argument("duplicate kerning pair");
        }
    }

    Proof out;
    out.slots.reserve(scalars.size());
    std::unordered_map<std::uint32_t, std::size_t> glyph_idx;
    std::vector<GlyphData> glyphs;
    std::vector<std::size_t> slot_glyph;
    slot_glyph.reserve(scalars.size());
    std::size_t unique_segs = 0, total_segs = 0;
    std::int64_t pen_x = 0;

    for (std::size_t i = 0; i < scalars.size(); ++i) {
        check_stop(stop);
        const std::uint32_t sc = scalars[i];
        if (!valid_scalar(sc)) throw std::invalid_argument("invalid scalar");
        const auto lit = letter_map.find(sc);
        if (lit == letter_map.end()) throw std::invalid_argument("missing scalar in design");
        const Letter &letter = *lit->second;

        auto [git, inserted] = glyph_idx.emplace(sc, glyphs.size());
        if (inserted) {
            if (letter.outline.units_per_em != design.options.units_per_em) throw std::invalid_argument("mismatched outline units_per_em");
            if (letter.outline.frame != "glyph-origin-x-right-y-up") throw std::invalid_argument("unsupported outline frame");
            GlyphData gd;
            gd.contours.reserve(letter.outline.contours.size());
            for (const Contour &c : letter.outline.contours) {
                if (c.empty()) throw std::invalid_argument("empty contour");
                std::vector<Seg2> segs;
                segs.reserve(c.size());
                for (std::size_t si = 0; si < c.size(); ++si) {
                    if ((si & 63u) == 0u) check_stop(stop);
                    const Segment &seg = c[si], &next_seg = c[(si + 1) % c.size()];
                    if (seg.size() < 2 || seg.size() > 4) throw std::invalid_argument("invalid segment degree");
                    if (next_seg.empty() || seg.back() != next_seg.front()) throw std::invalid_argument("open contour");
                    if (++unique_segs > kMaxUniqueSegments) throw std::runtime_error("unique segment limit exceeded");
                    Seg2 s2;
                    s2.n = static_cast<std::uint8_t>(seg.size());
                    for (std::size_t pi = 0; pi < seg.size(); ++pi) s2.p[pi] = {checked_coord(seg[pi].x), checked_coord(seg[pi].y)};
                    expand_seg_bbox(s2, gd.has_ink, gd.min_x, gd.max_x, gd.min_y, gd.max_y);
                    segs.push_back(s2);
                    ++gd.seg_count;
                }
                gd.contours.push_back(std::move(segs));
            }
            glyphs.push_back(std::move(gd));
        }

        const std::size_t gi = git->second;
        slot_glyph.push_back(gi);
        total_segs += glyphs[gi].seg_count;
        if (total_segs > kMaxTotalSegments) throw std::runtime_error("total segment limit exceeded");
        int kern = 0;
        if (i + 1 < scalars.size()) {
            if (const auto kit = kern_map.find((static_cast<std::uint64_t>(sc) << 32) | scalars[i + 1]); kit != kern_map.end()) {
                kern = kit->second;
            }
        }
        out.slots.push_back(ProofSlot{sc, pen_x, letter.advance, kern});
        pen_x += static_cast<std::int64_t>(letter.advance) + static_cast<std::int64_t>(kern);
    }
    out.advance = pen_x;

    double min_x = std::min(0.0, static_cast<double>(out.advance)), max_x = std::max(0.0, static_cast<double>(out.advance));
    double min_y = std::min(0.0, static_cast<double>(design.options.descent)), max_y = std::max(0.0, static_cast<double>(design.options.ascent));
    for (std::size_t i = 0; i < out.slots.size(); ++i) {
        const double sx = static_cast<double>(out.slots[i].x);
        min_x = std::min(min_x, sx);
        max_x = std::max(max_x, sx + static_cast<double>(out.slots[i].advance));
        if (const GlyphData &gd = glyphs[slot_glyph[i]]; gd.has_ink) {
            min_x = std::min(min_x, sx + gd.min_x); max_x = std::max(max_x, sx + gd.max_x);
            min_y = std::min(min_y, gd.min_y); max_y = std::max(max_y, gd.max_y);
        }
    }

    const double content_w = std::max(1.0, max_x - min_x), content_h = std::max(1.0, max_y - min_y);
    double scale = static_cast<double>(ppem) / static_cast<double>(design.options.units_per_em);
    double pad = std::clamp(std::round(static_cast<double>(ppem) * 0.125), 4.0, 16.0);
    double fit = 1.0;
    if (content_w * scale > kMaxDim - 2.0 * pad) fit = std::min(fit, (kMaxDim - 2.0 * pad) / (content_w * scale));
    if (content_h * scale > kMaxDim - 2.0 * pad) fit = std::min(fit, (kMaxDim - 2.0 * pad) / (content_h * scale));
    scale *= fit;
    int img_w = std::clamp(static_cast<int>(std::ceil(content_w * scale + 2.0 * pad)), 1, kMaxDim);
    int img_h = std::clamp(static_cast<int>(std::ceil(content_h * scale + 2.0 * pad)), 1, kMaxDim);
    while (static_cast<std::int64_t>(img_w) * img_h > kMaxPixels) {
        const double r = std::sqrt(static_cast<double>(kMaxPixels) / (static_cast<double>(img_w) * img_h)) * 0.99;
        scale *= r;
        pad = std::max(2.0, pad * r);
        img_w = std::clamp(static_cast<int>(std::ceil(content_w * scale + 2.0 * pad)), 1, kMaxDim);
        img_h = std::clamp(static_cast<int>(std::ceil(content_h * scale + 2.0 * pad)), 1, kMaxDim);
    }

    const double ox = 0.5 * (static_cast<double>(img_w) - (max_x - min_x) * scale) - min_x * scale;
    const double oy = 0.5 * (static_cast<double>(img_h) - (max_y - min_y) * scale) + max_y * scale;

    for (GlyphData &gd : glyphs) {
        check_stop(stop);
        for (const auto &c : gd.contours) {
            for (const Seg2 &s : c) {
                auto xf = [&](Vec2 p) -> Vec2 { return {p.x * scale, oy - p.y * scale}; };
                if (s.n == 2) add_edge(gd.edges, xf(s.p[0]), xf(s.p[1]));
                else if (s.n == 3) flatten_quad(gd.edges, xf(s.p[0]), xf(s.p[1]), xf(s.p[2]), 0);
                else flatten_cubic(gd.edges, xf(s.p[0]), xf(s.p[1]), xf(s.p[2]), xf(s.p[3]), 0);
            }
        }
        std::sort(gd.edges.begin(), gd.edges.end(), [](const Edge &a, const Edge &b) { return a.ymin < b.ymin; });
        for (const Edge &e : gd.edges) gd.max_edge_y = std::max(gd.max_edge_y, e.ymax);
    }

    std::size_t total_edges = 0;
    for (std::size_t gi : slot_glyph) {
        total_edges += glyphs[gi].edges.size();
        if (total_edges > kMaxTotalEdges) throw std::runtime_error("total edge limit exceeded");
    }

    std::vector<std::int64_t> x_guides;
    if (guides) {
        x_guides.reserve(out.slots.size() + 1);
        for (const ProofSlot &sl : out.slots) x_guides.push_back(sl.x);
        x_guides.push_back(out.advance);
        std::sort(x_guides.begin(), x_guides.end());
        x_guides.erase(std::unique(x_guides.begin(), x_guides.end()), x_guides.end());
    }

    std::vector<float> canvas(static_cast<std::size_t>(img_w) * static_cast<std::size_t>(img_h), 1.0f);
    if (guides) {
        auto hline = [&](double dy, float shade) {
            const int py = static_cast<int>(std::lround(oy - dy * scale));
            if (py < 0 || py >= img_h) return;
            const std::size_t row = static_cast<std::size_t>(py) * static_cast<std::size_t>(img_w);
            for (int px = 0; px < img_w; ++px) canvas[row + static_cast<std::size_t>(px)] = std::min(canvas[row + static_cast<std::size_t>(px)], shade);
        };
        auto vline = [&](double dx, float shade) {
            const int px = static_cast<int>(std::lround(dx * scale + ox));
            if (px < 0 || px >= img_w) return;
            for (int py = 0; py < img_h; ++py) {
                const std::size_t idx = static_cast<std::size_t>(py) * static_cast<std::size_t>(img_w) + static_cast<std::size_t>(px);
                canvas[idx] = std::min(canvas[idx], shade);
            }
        };
        for (std::int64_t gx : x_guides) vline(static_cast<double>(gx), 0.88f);
        hline(static_cast<double>(design.options.ascent), 0.84f);
        hline(static_cast<double>(design.options.descent), 0.84f);
        hline(0.0, 0.72f);
    }

    std::size_t crossings_used = 0;
    for (std::size_t i = 0; i < out.slots.size(); ++i) {
        check_stop(stop);
        rasterize_glyph(glyphs[slot_glyph[i]], static_cast<double>(out.slots[i].x) * scale + ox, scale, img_w, img_h,
                        canvas, crossings_used, stop);
    }
    out.png = encode_png(img_w, img_h, canvas, stop);

    const double vb_x = -ox / scale, vb_y = -oy / scale;
    const double vb_w = static_cast<double>(img_w) / scale, vb_h = static_cast<double>(img_h) / scale;
    std::string &svg = out.svg;
    svg.reserve(1024 + total_segs * 32);
    svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"";
    append_i64(svg, img_w); svg += "\" height=\""; append_i64(svg, img_h);
    svg += "\" viewBox=\""; append_num(svg, vb_x); svg.push_back(' '); append_num(svg, vb_y);
    svg.push_back(' '); append_num(svg, vb_w); svg.push_back(' '); append_num(svg, vb_h);
    svg += "\"><rect x=\""; append_num(svg, vb_x); svg += "\" y=\""; append_num(svg, vb_y);
    svg += "\" width=\""; append_num(svg, vb_w); svg += "\" height=\""; append_num(svg, vb_h);
    svg += "\" fill=\"#ffffff\"/>";

    if (guides) {
        svg += "<g fill=\"none\" stroke-width=\""; append_num(svg, 1.0 / scale); svg += "\">";
        auto svg_line = [&](double x1, double y1, double x2, double y2, const char *col) {
            svg += "<line x1=\""; append_num(svg, x1); svg += "\" y1=\""; append_num(svg, y1);
            svg += "\" x2=\""; append_num(svg, x2); svg += "\" y2=\""; append_num(svg, y2);
            svg += "\" stroke=\""; svg += col; svg += "\"/>";
        };
        for (std::int64_t gx : x_guides) svg_line(static_cast<double>(gx), vb_y, static_cast<double>(gx), vb_y + vb_h, "#dddddd");
        svg_line(vb_x, -static_cast<double>(design.options.ascent), vb_x + vb_w, -static_cast<double>(design.options.ascent), "#cccccc");
        svg_line(vb_x, -static_cast<double>(design.options.descent), vb_x + vb_w, -static_cast<double>(design.options.descent), "#cccccc");
        svg_line(vb_x, 0.0, vb_x + vb_w, 0.0, "#999999");
        svg += "</g>";
    }

    svg += "<g fill=\"#000000\" fill-rule=\"nonzero\">";
    for (std::size_t i = 0; i < out.slots.size(); ++i) {
        check_stop(stop);
        const GlyphData &gd = glyphs[slot_glyph[i]];
        if (gd.contours.empty()) continue;
        const double sx = static_cast<double>(out.slots[i].x);
        svg += "<path d=\"";
        for (std::size_t ci = 0; ci < gd.contours.size(); ++ci) {
            if (ci > 0) svg.push_back(' ');
            const auto &c = gd.contours[ci];
            svg.push_back('M'); append_pt(svg, sx + c[0].p[0].x, -c[0].p[0].y);
            for (const Seg2 &s : c) {
                if (s.n == 2) {
                    svg += " L"; append_pt(svg, sx + s.p[1].x, -s.p[1].y);
                } else if (s.n == 3) {
                    svg += " Q"; append_pt(svg, sx + s.p[1].x, -s.p[1].y);
                    svg.push_back(' '); append_pt(svg, sx + s.p[2].x, -s.p[2].y);
                } else {
                    svg += " C"; append_pt(svg, sx + s.p[1].x, -s.p[1].y);
                    svg.push_back(' '); append_pt(svg, sx + s.p[2].x, -s.p[2].y);
                    svg.push_back(' '); append_pt(svg, sx + s.p[3].x, -s.p[3].y);
                }
            }
            svg += " Z";
            if (svg.size() > kMaxSvgBytes) throw std::runtime_error("svg size limit exceeded");
        }
        svg += "\"/>";
    }
    svg += "</g></svg>";
    if (svg.size() > kMaxSvgBytes) throw std::runtime_error("svg size limit exceeded");
    return out;
}

} // namespace glyphometry::mcp
