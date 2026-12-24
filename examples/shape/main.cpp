// Shapes a line of UTF-8 text with a font's GSUB, GPOS and GDEF tables and
// prints one glyph per line, in design units at the default location:
//
//   glyphometry-shape font.ttf "office" [--script latn] [--language ENG]
//                     [--features liga,kern,...] [--no-features]
//
// Output lines: <glyph id> <glyph name or -> <cluster> <x advance> <y advance> <x offset> <y offset>
// The cluster is the index of the first character the glyph came from.

#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace glyphometry;

namespace {
std::u32string decode_utf8(const std::string &in) {
    std::u32string out;
    for (std::size_t i = 0; i < in.size();) {
        const auto c = static_cast<unsigned char>(in[i]);
        const std::size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (n == 0 || i + n > in.size()) throw std::invalid_argument("text is not UTF-8");
        char32_t cp = n == 1 ? c : c & (0x7F >> n);
        for (std::size_t k = 1; k < n; ++k) {
            const auto t = static_cast<unsigned char>(in[i + k]);
            if ((t >> 6) != 2) throw std::invalid_argument("text is not UTF-8");
            cp = (cp << 6) | (t & 0x3F);
        }
        out.push_back(cp);
        i += n;
    }
    return out;
}

std::string pad_tag(std::string tag) {
    if (tag.size() > 4) throw std::invalid_argument("tags have at most four characters: " + tag);
    tag.resize(4, ' ');
    return tag;
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 3) {
        std::cerr << "usage: glyphometry-shape font.ttf text [--script tag] [--language tag] "
                     "[--features a,b,c] [--no-features]\n";
        return 2;
    }
    ShapeOptions options;
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument(arg + " needs a value");
            return argv[++i];
        };
        if (arg == "--script") options.script = pad_tag(value());
        else if (arg == "--language") options.language = pad_tag(value());
        else if (arg == "--no-features") options.features.clear();
        else if (arg == "--features") {
            options.features.clear();
            const auto list = value();
            for (std::size_t start = 0; start <= list.size();) {
                const auto comma = list.find(',', start);
                const auto tag = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                if (!tag.empty()) options.features.push_back(pad_tag(tag));
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
        } else throw std::invalid_argument("unknown option " + arg);
    }
    const FontFace face{std::string(argv[1])};
    const Font font = face.font();
    const Shaper shaper{face};
    for (const auto &g : shaper.shape(decode_utf8(argv[2]), options)) {
        const auto &names = font.names();
        std::cout << g.glyph << ' ' << (g.glyph < names.size() && !names[g.glyph].empty() ? names[g.glyph] : "-")
                  << ' ' << g.cluster << ' ' << g.x_advance << ' ' << g.y_advance << ' ' << g.x_offset << ' '
                  << g.y_offset << '\n';
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << "glyphometry-shape: " << e.what() << '\n';
    return 1;
}
