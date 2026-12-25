// Colors of fonts: palettes, layers and paints of COLR, pictures of CBDT and
// sbix, SVG documents, and the outlines behind them. The COLR and CPAL tables
// were compiled by fontTools; the values are those they were compiled from.
#include <glyphometry/color.hpp>
#include <glyphometry/font.hpp>

#include "color_tables.hpp"
#include "sfnt_build.hpp"
#include "table_writer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace {
using namespace glyphometry;
using Table = std::vector<std::uint8_t>;

constexpr std::string_view colr0 =
    "000000010000000e000000140002000100000002000200000003ffff";
constexpr std::string_view colr =
    "0001000000000000000000000000000000220000006d000000dc00000000000000f10000000300040000001600050000001c00060000002c"
    "010300000000200000080500000b0b000402000140001300001040002000000a0014000000000a0000060002030000400000000004000000"
    "030000001000000026000000440a00000600020400004a0001fffe00030004000500060e000008000affec0a00000600030600002c000100"
    "0200030004000500061a00000a2000006400320a00000600020800000c00070008d00020000200023000000120001000ffff400001000000"
    "010004000400000c01fff6ffec012c019000010000000c000100000016000100010000400040000005000100010000200000000004fffaf0"
    "00";
constexpr std::string_view cpal =
    "00010002000200040000001c000000020000002c00000034000000380000ffffff660099000000ffffffffff0000000100000002ffff0100"
    "0101ffff";

void check(bool ok, const std::string &why) {
    if (!ok)
        throw std::runtime_error(why);
}

template <class Error, class Action> void rejects(const Action &action, const std::string &what) {
    try {
        action();
    } catch (const Error &) {
        return;
    }
    throw std::runtime_error(what + " was accepted");
}

Table bytes(std::string_view hex) {
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    Table out;
    for (std::size_t i = 0; i < hex.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(digit(hex[i]) << 4 | digit(hex[i + 1])));
    return out;
}

template <std::size_t N> bool near(const std::array<double, N> &a, const std::array<double, N> &b) {
    for (std::size_t i = 0; i < N; ++i)
        if (std::abs(a[i] - b[i]) > 1e-9)
            return false;
    return true;
}

template <class Step> const Step &step(const Paint &paint) {
    const auto *found = std::get_if<Step>(&paint.step);
    check(found, "another kind of paint");
    return *found;
}

void check_line(const ColorLine &line) {
    check(line.extend == ColorLine::Extend::reflect && line.stops.size() == 2, "color line");
    check(line.stops[0].offset == 0.25 && line.stops[0].color == PaletteColor{PaletteColor::text_color, 1} &&
              line.stops[1].offset == 0.75 && line.stops[1].color == PaletteColor{1, 0.5},
          "stops of a color line");
}

void palettes() {
    const auto table = bytes(cpal);
    const sfnt::Palettes read({table});
    check(read.palettes.size() == 2 && read.palettes[0].colors.size() == 2, "palettes");
    const auto &[day, night] = std::tie(read.palettes[0], read.palettes[1]);
    check(day.colors[0] == Color{255, 0, 0} && day.colors[1] == Color{0, 102, 255, 153}, "colors");
    check(day.for_light_background && !day.for_dark_background && !day.name, "a palette for light backgrounds");
    check(!night.for_light_background && night.for_dark_background && night.name == 256u, "a palette for dark ones");
    check(read.entry_names.size() == 2 && read.entry_names[0] && !read.entry_names[1], "names of the entries");
    for (std::size_t size = 0; size < table.size(); ++size)
        rejects<std::runtime_error>([&] { sfnt::Palettes({std::span(table).first(size)}); }, "a cut CPAL table");
}

void layers() {
    const auto table = bytes(colr0);
    const sfnt::ColorLayers read({table}, 12);
    check(read.layers(1) == std::vector<ColorLayer>{{2, 0}, {3, PaletteColor::text_color}}, "layers");
    check(read.layers(2).empty() && !read.paint(2, nullptr), "a glyph without layers");
    const auto paint = read.paint(1, nullptr);
    check(paint && step<Paint::Glyph>(*paint).glyph == 1 && !step<Paint::Glyph>(*paint).clip, "layers as a paint");
    const auto &second = paint->below.at(0).below.at(1);
    check(step<Paint::Outline>(second).glyph == 3 &&
              step<Paint::Solid>(second.below.at(0)).color.entry == PaletteColor::text_color,
          "the second layer as a paint");
    rejects<std::runtime_error>([&] { (void)sfnt::ColorLayers({table}, 1); }, "a base glyph outside the font");
    rejects<std::runtime_error>([&] { (void)sfnt::ColorLayers({table}, 3).layers(1); }, "a layer outside the font");
}

using StoreLocation = std::optional<sfnt::StoreInstance>;

void paints() {
    const auto table = bytes(colr);
    const sfnt::ColorLayers read({table}, 12, 1);
    const auto picture = read.paint(4, nullptr);
    check(picture && step<Paint::Glyph>(*picture).clip == std::array<double, 4>{-10, -20, 300, 400}, "clip box");
    const auto &layers = picture->below.at(0);
    (void)step<Paint::Layers>(layers);
    check(layers.below.size() == 3, "layers of a paint");

    check(step<Paint::Outline>(layers.below[0]).glyph == 2, "outline");
    const auto &linear = step<Paint::LinearGradient>(layers.below[0].below.at(0));
    check_line(linear.line);
    check(linear.points == std::array<double, 6>{1, -2, 3, 4, 5, 6}, "linear gradient");
    check(step<Paint::Transform>(layers.below[1]).matrix == std::array<double, 6>{1, 0, 0, 1, 10, -20}, "translation");
    const auto &radial = step<Paint::RadialGradient>(layers.below[1].below.at(0).below.at(0));
    check_line(radial.line);
    check(radial.circles == std::array<double, 6>{1, 2, 3, 4, 5, 6}, "radial gradient");
    check(near(step<Paint::Transform>(layers.below[2]).matrix, {0, 1, -1, 0, 150, -50}), "turn around a center");
    const auto &sweep = step<Paint::SweepGradient>(layers.below[2].below.at(0).below.at(0));
    check_line(sweep.line);
    check(near<4>({sweep.x, sweep.y, sweep.start, sweep.end}, {7, 8, 45, 270}), "sweep gradient");

    const auto mixed = read.paint(5, nullptr);
    const auto &composite = mixed->below.at(0);
    check(step<Paint::Composite>(composite).mode == Paint::Mode::source_in &&
              step<Paint::Glyph>(composite.below.at(0)).glyph == 4 &&
              step<Paint::Solid>(composite.below.at(1)).color == PaletteColor{1, 1},
          "composite");

    const auto scale = [&](const StoreLocation &location) {
        const auto paint = read.paint(6, location ? &*location : nullptr);
        const auto &changed = paint->below.at(0);
        return std::pair(step<Paint::Transform>(changed).matrix,
                         step<Paint::Solid>(changed.below.at(0).below.at(0)).color.alpha);
    };
    check(scale({}) == std::pair(std::array<double, 6>{1, 0, 0, 0.5, 0, 10}, 1.0), "scale around a center");
    const std::vector<Rational> bold{1}, middle{Rational(1, 2)};
    const auto at_bold = scale(StoreLocation(std::in_place, *read.store(), bold));
    check(near(at_bold.first, {1.5, 0, 0, 0.5, -7, 7}) && at_bold.second == 0.75, "a paint that varies");
    const auto at_middle = scale(StoreLocation(std::in_place, *read.store(), middle));
    check(near(at_middle.first, {1.25, 0, 0, 0.5, -3, 8.5}) && at_middle.second == 0.875, "a paint between masters");

    // Every damaged copy is read or rejected, and no picture grows without end.
    for (std::size_t at = 0; at < table.size(); ++at)
        for (const std::uint8_t value : {0, 1, 11, 127, 255}) {
            auto damaged = table;
            damaged[at] = value;
            try {
                const sfnt::ColorLayers tables({damaged}, 12, 1);
                const auto covered = tables.coverage();
                check(covered.size() == 12, "coverage of a damaged table");
                for (GlyphId glyph = 0; glyph < 12; ++glyph)
                    (void)tables.paint(glyph, nullptr);
            } catch (const std::runtime_error &) {
            }
        }
    // The composite of glyph 5 draws glyph 4. Made to draw itself, it has no end.
    auto endless = table;
    const auto name = std::find(endless.begin(), endless.end() - 2, std::uint8_t{11});
    for (auto at = name; at != endless.end(); at = std::find(at + 1, endless.end(), std::uint8_t{11}))
        if (at + 2 < endless.end() && at[1] == 0 && at[2] == 4) {
            at[2] = 5;
            rejects<std::runtime_error>([&] { (void)sfnt::ColorLayers({endless}, 12, 1).paint(5, nullptr); },
                                        "a glyph that draws itself");
            return;
        }
    throw std::runtime_error("the paint of another glyph is missing");
}

constexpr std::array<std::uint8_t, 24> png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13,
                                           'I',  'H', 'D', 'R', 0,    0,    0,    7,    0, 0, 0, 5};

void sbix_pictures() {
    // Two sizes, the larger one first. Glyph 1 has a picture of its own in
    // both, glyph 2 repeats it in the larger one, and glyph 0 has none.
    detail::TableWriter out;
    out.u16(1);
    out.u16(1);
    out.u32(2);
    out.u32(16);
    const std::size_t glyph = 8 + png.size();
    out.u32(16 + 4 + 16 + glyph + 10);
    for (const unsigned ppem : {64, 20}) {
        const std::size_t first = 4 + 16, repeated = ppem == 64 ? 10 : 0;
        out.u16(ppem);
        out.u16(72);
        for (const auto offset : {first, first, first + glyph, first + glyph + repeated})
            out.u32(offset);
        out.i16(-3);
        out.i16(ppem == 64 ? 9 : 2);
        for (const char c : {'p', 'n', 'g', ' '})
            out.u8(static_cast<std::uint8_t>(c));
        for (const auto byte : png)
            out.u8(byte);
        if (repeated) {
            out.u32(0);
            for (const char c : {'d', 'u', 'p', 'e'})
                out.u8(static_cast<std::uint8_t>(c));
            out.u16(1);
        }
    }
    const auto table = out.take();
    const sfnt::Pictures read({table}, 3);
    check(read.sizes() == std::vector<unsigned>{20, 64}, "sizes of sbix");
    check(read.coverage() == std::vector<bool>{false, true, true}, "glyphs of sbix");
    const auto small = read.find(1, 12), large = read.find(1, 21), largest = read.find(1, 500);
    check(small && small->pixels_per_em == 20 && small->bottom == 2, "the next size up");
    check(large && large->pixels_per_em == 64 && largest && largest->pixels_per_em == 64, "the largest size");
    check(large->format == "png " && large->data.size() == png.size() && large->width == 7 && large->height == 5 &&
              large->left == -3 && large->bottom == 9,
          "a picture of sbix");
    check(read.find(2, 20)->pixels_per_em == 64 && !read.find(0, 20), "a repeated picture");
}

void cbdt_pictures() {
    // One size with one range of glyphs: glyph 1 has a picture, glyph 2 none.
    detail::TableWriter data, index;
    data.u32(0x00030000);
    for (const unsigned metric : {5, 7, 254, 4, 9}) // height, width, left, top, advance
        data.u8(metric);
    data.u32(png.size());
    for (const auto byte : png)
        data.u8(byte);
    const std::size_t length = 9 + png.size();
    index.u32(0x00030000);
    index.u32(1);
    index.u32(56);
    index.u32(8 + 20);
    index.u32(1);
    index.u32(0);
    for (int i = 0; i < 24; ++i)
        index.u8(0);
    index.u16(1);
    index.u16(2);
    for (const unsigned value : {30, 30, 32, 1}) // pixels per em, depth, flags
        index.u8(value);
    index.u16(1);
    index.u16(2);
    index.u32(8);
    index.u16(1);
    index.u16(17);
    index.u32(4);
    for (const auto offset : {std::size_t{0}, length, length})
        index.u32(offset);
    const auto cblc = index.take(), cbdt = data.take();
    const sfnt::Pictures read({cblc}, {cbdt}, 3);
    check(read.coverage() == std::vector<bool>{false, true, false}, "glyphs of CBDT");
    const auto picture = read.find(1, 0xFFFF);
    check(picture && picture->pixels_per_em == 30 && picture->width == 7 && picture->height == 5 &&
              picture->left == -2 && picture->bottom == -1 && picture->data.size() == png.size(),
          "a picture of CBDT");
    for (std::size_t size = 0; size < cblc.size(); ++size)
        rejects<std::runtime_error>(
            [&] { (void)sfnt::Pictures({std::span(cblc).first(size)}, {cbdt}, 3).coverage(); }, "a cut CBLC table");
}

// A font with color tables keeps its other glyphs and their outlines.
void colored_font(const std::filesystem::path &path) {
    const FontFace plain(path);
    const auto layered = bytes(colr), palette = bytes(cpal);
    std::vector<sfnt::TableBytes> tables{{0x434F4C52, layered}, {0x4350414C, palette}};
    for (const std::string_view tag : {"cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp"}) {
        std::uint32_t number = 0;
        for (const char c : tag)
            number = number << 8 | static_cast<unsigned char>(c);
        tables.push_back({number, *plain.table(tag)});
    }
    const FontFace face(sfnt::build_sfnt(0x00010000, tables));
    const ColorFont colors(face);
    check(colors.describes(5) && !colors.describes(2) && colors.paint(5) && !colors.paint(2), "colored glyphs");
    check(colors.resolve({1, 0.5}) == Color{0, 102, 255, 77}, "a faded color");
    check(colors.resolve({PaletteColor::text_color, 1}, 0, {9, 8, 7, 6}) == Color{9, 8, 7, 6}, "the text color");
    check(colors.picture_sizes().empty() && !colors.picture(5) && !colors.svg(5), "a font without pictures");
    rejects<std::out_of_range>([&] { (void)colors.paint(face.glyph_count()); }, "a glyph outside the font");

    const Font font(face), original(plain);
    check(font.limitation().empty() && font.has_color(5) && !font.has_color(2), "color of a font's glyphs");
    check(font.outline(2).contours == original.outline(2).contours &&
              font.stored_outline(5).contours == original.outline(5).contours, "outlines");
    rejects<Unsupported>([&] { (void)font.outline(5); }, "the outline of a glyph with color");
}

void svg_font(const std::filesystem::path &path) {
    const ColorFont colors{FontFace(path)};
    check(colors.describes(1561) && !colors.describes(9) && !colors.svg(9), "glyphs with SVG");
    const auto text = colors.svg(1561);
    check(text && text->size() == 312 && text->starts_with("<svg id=\"glyph1561\""), "a compressed SVG document");
}

} // namespace

int main(int argc, char **argv) try {
    check(argc == 3, "usage: color_test Atkinson.ttf SourceCodePro.otf");
    palettes();
    layers();
    paints();
    sbix_pictures();
    cbdt_pictures();
    colored_font(argv[1]);
    svg_font(argv[2]);
    std::cout << "palettes, layers, paints, pictures and SVG documents agree with what they were made from\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
