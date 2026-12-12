#include <glyphometry/font.hpp>
#include "sfnt_reader.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace {
using namespace glyphometry;

void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

template <class Action> void unsupported(Action action) {
    try {
        action();
    } catch (const Unsupported &) {
        return;
    }
    throw std::runtime_error("SVG glyph was treated as a monochrome outline");
}

void mixed(const char *path) {
    std::ifstream in(path, std::ios::binary);
    check(in.good(), "missing mixed font");
    const std::vector<std::uint8_t> source((std::istreambuf_iterator<char>(in)), {});
    const Font font(source);
    check(font.limitation().empty() && !font.outline(9).contours.empty(), "unrelated monochrome glyph");
    const sfnt::Bytes bytes{source};
    std::size_t svg = 0;
    for (std::size_t i = 0; i < bytes.u16(4); ++i) {
        const auto offset = 12 + i * 16;
        if (bytes.string(offset, 4) == "SVG ")
            svg = bytes.u32(offset + 8);
    }
    check(svg != 0, "missing SVG table");
    const auto list = svg + bytes.u32(svg + 2);
    check(bytes.u16(list) == 13, "fixture range count");
    for (unsigned i = 0; i < 13; ++i) {
        const auto first = bytes.u16(list + 2 + 12 * i), last = bytes.u16(list + 4 + 12 * i);
        unsupported([&] { (void)font.outline(first); });
        unsupported([&] { (void)font.sourced_outline(last); });
    }

    auto mutate = [&](std::size_t at, unsigned n) {
        auto copy = source;
        copy.at(at) = static_cast<std::uint8_t>(n >> 8);
        copy.at(at + 1) = static_cast<std::uint8_t>(n);
        return copy;
    };
    auto malformed = [&](std::size_t at, unsigned n) {
        const auto bad = mutate(at, n);
        try {
            (void)Font(bad);
        } catch (const std::runtime_error &) {
            return;
        }
        throw std::runtime_error("invalid SVG index accepted");
    };
    malformed(svg + 4, 0);
    malformed(svg + 8, 1);
    malformed(list, 0);
    malformed(list, 65535);
    malformed(list + 4, 0);
    malformed(list + 4, 65535);
    malformed(list + 14, bytes.u16(list + 4));
    malformed(list + 8, 1);
    malformed(list + 10, 65535);
    const auto newer = mutate(svg, 1);
    check(!Font(newer).limitation().empty(), "unknown index version");

    // A document may cover several consecutive glyphs. Exercise an
    // interior id and the first ordinary glyph just outside that range.
    const auto first = bytes.u16(list + 2);
    const auto wider = mutate(list + 2, first - 3);
    const Font ranged(wider);
    unsupported([&] { (void)ranged.outline(first - 1); });
    (void)ranged.outline(first - 4);
}
} // namespace

int main(int argc, char **argv) {
    check(argc == 3, "expected two fonts");
    mixed(argv[1]);
    mixed(argv[2]);
}
