#include <glyphometry/font.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
using namespace glyphometry;
void require(bool value, const char* why) {
    if (!value) throw std::runtime_error(why);
}
void unsupported(const Font& font, GlyphId gid) {
    try { (void)font.outline(gid); }
    catch (const Unsupported&) { return; }
    throw std::runtime_error("Expected explicit reader limitation");
}
void run(const std::filesystem::path& dir) {
    const Font font(dir/"coordinate-cases.ttf");
    std::ifstream file(dir/"coordinate-cases.ttf", std::ios::binary);
    std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>{file}, {});
    const Font memory{std::span<const std::uint8_t>{bytes}};
    std::fill(bytes.begin(), bytes.end(), 0);
    require(memory.sha256() == font.sha256() && memory.outline(3).contours == font.outline(3).contours,
            "Owned memory font lost its source");
    require(font.sha256() == "a26a848065b0d8c911f042ed516a615509c9bfbfbd0370e5c1be694575b2942a", "Fixture hash changed");
    const auto simple = font.sourced_outline(1), comp = font.sourced_outline(2);
    require(simple.components.root_placement.dx == -7, "Simple origin shift");
    require(simple.outline.contours.at(0).at(0).front() == Point{3,0}, "Simple horizontal origin");
    require(comp.components.root_placement.dx == -85, "Composite origin shift");
    require(comp.outline.contours == font.outline(4).contours, "Equivalent flattened glyph");
    require(comp.components.instances.at(0).local.dx == 100 && comp.components.instances.at(0).placed.dx == 15,
            "Stored placement and final placement");
    const auto nested = font.sourced_outline(3);
    require(nested.components.instances.size() == 2, "Expected nested source");
    const auto& child = nested.components.instances.at(1);
    require(child.placed.apply({10,0}) == Point{81,50}, "Nested source placement");
    require(nested.outline.contours.at(0).at(0).front() == child.placed.apply({10,0}), "Nested outline placement");
    for (GlyphId gid : {5,10,11,13,14}) {
        const auto instance = font.sourced_outline(gid);
        require(instance.components.root_placement.dx == -7, "Inherited horizontal origin");
        require(instance.outline.contours == font.outline(gid).contours, "Public reader paths disagree");
    }
    require(font.outline(6).contours.at(0).at(0).back() == Point{Rational(25)/2,Rational(45)/2},
            "Fractional implied midpoint");
    const Font cff(dir/"cubic-cases.otf");
    require(cff.sha256() == "e0f5828ac5ee3c99cacd949d7b1424a1c227c634b15f03f791db831d2104953c", "Cubic fixture hash changed");
    require(cff.outline(1).contours.at(0).at(1) == Segment{{30,15},{33,19},{38,25},{45,25}}, "Type 2 cubic");
    const auto attached = font.sourced_outline(9);
    const auto &second = attached.components.instances.at(1);
    require(second.attachment == PointAttachment{1, 0} && second.local.dx == 20 &&
                second.placed.dx == 20 && attached.outline.contours.size() == 2 &&
                attached.outline.contours[0][0].back() == attached.outline.contours[1][0].front(),
            "Stored point placement");
    unsupported(font,12);
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::runtime_error("Usage: reader_coordinates READER_FIXTURE_DIR");
        run(argv[1]);
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
