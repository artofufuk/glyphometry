#include "glyf_writer.hpp"

#include "big_endian.hpp"

#include <cstdlib>

namespace glyphometry::detail {
namespace {

constexpr std::uint8_t on_curve = 0x01, repeat = 0x08, overlap_simple = 0x40;

// The flag bits of one axis. For a short coordinate "same" means positive.
struct Axis {
    std::uint8_t is_short, same;
};
constexpr Axis x_axis{0x02, 0x10}, y_axis{0x04, 0x20};

constexpr bool fits_i16(std::int32_t v) { return v >= -32768 && v <= 32767; }

// Appends one step and returns its flag bits.
std::uint8_t append_step(std::vector<std::uint8_t> &out, std::int32_t step, Axis axis) {
    if (step == 0)
        return axis.same;
    if (std::abs(step) > 255) {
        append_u16(out, static_cast<std::uint32_t>(step));
        return 0;
    }
    out.push_back(static_cast<std::uint8_t>(std::abs(step)));
    return step > 0 ? axis.is_short | axis.same : axis.is_short;
}

void append_flags(std::vector<std::uint8_t> &out, std::span<const std::uint8_t> flags, std::size_t shortest_run) {
    for (std::size_t i = 0; i < flags.size();) {
        std::size_t run = 1;
        while (i + run < flags.size() && flags[i + run] == flags[i] && run < 256)
            ++run;
        if (run >= shortest_run) {
            out.push_back(flags[i] | repeat);
            out.push_back(static_cast<std::uint8_t>(run - 1));
        } else {
            out.insert(out.end(), run, flags[i]);
        }
        i += run;
    }
}

} // namespace

bool append_simple_glyph(std::vector<std::uint8_t> &out, const SimpleGlyph &glyph, std::size_t shortest_run) {
    append_u16(out, static_cast<std::uint32_t>(glyph.ends.size()));
    for (const auto edge : glyph.box)
        append_u16(out, static_cast<std::uint16_t>(edge));
    for (const auto end : glyph.ends)
        append_u16(out, end);
    append_u16(out, static_cast<std::uint32_t>(glyph.instructions.size()));
    out.insert(out.end(), glyph.instructions.begin(), glyph.instructions.end());

    std::vector<std::uint8_t> flags, xs, ys;
    flags.reserve(glyph.points.size());
    GlyfPoint previous;
    for (const auto &p : glyph.points) {
        const auto dx = p.x - previous.x, dy = p.y - previous.y;
        if (!fits_i16(dx) || !fits_i16(dy))
            return false;
        std::uint8_t flag = p.on_curve ? on_curve : 0;
        flag |= append_step(xs, dx, x_axis);
        flag |= append_step(ys, dy, y_axis);
        flags.push_back(flag);
        previous = p;
    }
    if (glyph.overlap && !flags.empty())
        flags.front() |= overlap_simple;
    append_flags(out, flags, shortest_run);
    out.insert(out.end(), xs.begin(), xs.end());
    out.insert(out.end(), ys.begin(), ys.end());
    return true;
}

} // namespace glyphometry::detail
