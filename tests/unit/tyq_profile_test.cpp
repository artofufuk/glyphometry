#include "profile.hpp"
#include <glyphometry/design.hpp>

#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;

void test() {
    FontDesign design;
    design.options.family = "Profile";
    design.options.postscript_name = "Profile-Regular";
    Outline bar;
    bar.units_per_em = 1000;
    const Point a{50,0}, b{50,600}, c{250,600}, d{250,0};
    bar.contours.push_back({{a,b}, {b,c}, {c,d}, {d,a}});
    design.letters = {{65,300,bar}, {66,300,bar}, {86,300,bar}};
    design.kerning = {{65,86,-10}};
    const auto font = compile_design(design).bytes;
    const auto face = FontFace::borrow(font);
    tyq::validate_profile(face, {});

    // Exercise the profile independently of the outer signature and checksums.
    // GID 2 is deliberately absent from the pair program.
    const auto reject = [&](std::string_view tag, std::size_t offset, unsigned value) {
        const auto table = face.table(tag).value();
        if (offset + 2 > table.size())
            throw std::logic_error("Bad profile fixture offset");
        auto copy = font;
        const auto pos = (table.data() - font.data()) + offset;
        copy.at(pos) = static_cast<std::uint8_t>(value >> 8);
        copy.at(pos + 1) = static_cast<std::uint8_t>(value);
        try {
            tyq::validate_profile(FontFace::borrow(copy), {});
        } catch (const std::exception &) {
            return;
        }
        throw std::runtime_error("Accepted inconsistent table " + std::string(tag));
    };
    const auto loca = face.table("loca").value();
    const std::size_t gid2 = (loca[10] << 8) | loca[11];
    reject("head", 50, 0);
    reject("maxp", 6, 3);
    reject("maxp", 26, 1);
    reject("hhea", 34, 1);
    reject("hmtx", 10, 45);
    reject("loca", 10, 3);
    reject("glyf", gid2, 0xffff);
    reject("glyf", gid2 + 6, 249);
    reject("glyf", gid2 + 12, 1);
}
} // namespace

int main() try {
    test();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
