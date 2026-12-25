// Writes a font with only some of its characters.
//
//   glyphometry-subset font.ttf "ABC abc" small.ttf [--compact] [--names]
//
// The result still shapes text and varies, for a web page. With --compact its
// glyphs are renumbered and it holds no more than a document needs to draw
// them; the old number of every glyph is then printed in the new order.

#include <glyphometry/font.hpp>
#include <glyphometry/subset.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace glyphometry;

int main(int argc, char **argv) try {
    if (argc < 4) {
        std::cerr << "usage: glyphometry-subset font characters output [--compact] [--names]\n";
        return 2;
    }
    SubsetOptions options;
    for (const unsigned char byte : std::string(argv[2])) {
        if ((byte & 0xC0) != 0x80)
            options.characters.push_back(byte < 0x80 ? byte : byte < 0xE0 ? byte & 0x1F : byte < 0xF0 ? byte & 0x0F
                                                                                                     : byte & 0x07);
        else if (!options.characters.empty())
            options.characters.back() = options.characters.back() << 6 | (byte & 0x3F);
    }
    for (int i = 4; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--compact")
            options.numbering = SubsetOptions::Numbering::compact;
        else if (option == "--names")
            options.glyph_names = true;
        else
            throw std::invalid_argument("unknown option " + option);
    }
    const FontFace face{std::filesystem::path(argv[1])};
    const auto subset = subset_font(face, options);
    std::ofstream out(argv[3], std::ios::binary);
    out.write(reinterpret_cast<const char *>(subset.font.data()), static_cast<std::streamsize>(subset.font.size()));
    if (!out.flush())
        throw std::runtime_error(std::string("cannot write ") + argv[3]);
    std::cout << subset.glyphs.size() << " of " << face.glyph_count() << " glyphs, " << subset.font.size()
              << " bytes\n";
    if (options.numbering == SubsetOptions::Numbering::compact) {
        for (const auto glyph : subset.glyphs)
            std::cout << glyph << ' ';
        std::cout << '\n';
    }
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
