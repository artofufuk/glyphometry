// Shapes a run of UTF-8 text and prints one glyph per line in visual order,
// in design units:
//
//   glyphometry-shape font.ttf "office" [--script latn] [--language ENG]
//                     [--direction ltr|rtl|ttb|btt] [--location wght=650,...]
//                     [--features liga,kern,...] [--no-features] [--set salt=2,-kern,...]
//
// --features applies the listed features and no others. --set changes
// features and keeps the default ones.
// Output lines: <glyph id> <glyph name or -> <cluster> <x advance> <y advance> <x offset> <y offset>
// The cluster is the index of the first character the glyph came from.

#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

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

std::vector<std::string> split(const std::string &list) {
    std::vector<std::string> out;
    for (std::size_t start = 0; start < list.size();) {
        const auto comma = std::min(list.find(',', start), list.size());
        if (comma > start) out.push_back(list.substr(start, comma - start));
        start = comma + 1;
    }
    return out;
}

Direction parse_direction(const std::string &name) {
    if (name == "ltr") return Direction::left_to_right;
    if (name == "rtl") return Direction::right_to_left;
    if (name == "ttb") return Direction::top_to_bottom;
    if (name == "btt") return Direction::bottom_to_top;
    throw std::invalid_argument("unknown direction " + name);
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
                     "[--direction ltr|rtl|ttb|btt] [--location tag=value,...] "
                     "[--features a,b,c] [--no-features] [--set a=2,-b,...]\n";
        return 2;
    }
    ShapeOptions options;
    AxisLocation location;
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument(arg + " needs a value");
            return argv[++i];
        };
        if (arg == "--script") options.script = pad_tag(value());
        else if (arg == "--language") options.language = pad_tag(value());
        else if (arg == "--direction") options.direction = parse_direction(value());
        else if (arg == "--no-features") options.default_features = false;
        else if (arg == "--features") {
            options.default_features = false;
            for (const auto &tag : split(value())) options.features.push_back({pad_tag(tag)});
        } else if (arg == "--set") {
            for (auto item : split(value())) {
                const bool off = item.front() == '-';
                const auto equals = std::min(item.find('='), item.size());
                const auto number = equals < item.size() ? std::stoul(item.substr(equals + 1)) : off ? 0 : 1;
                options.features.push_back({pad_tag(item.substr(off, equals - off)), static_cast<unsigned>(number)});
            }
        } else if (arg == "--location") {
            for (const auto &item : split(value())) {
                const auto equals = item.find('=');
                if (equals == std::string::npos) throw std::invalid_argument("--location needs axis=value");
                location[item.substr(0, equals)] = Rational{std::stod(item.substr(equals + 1))};
            }
        } else throw std::invalid_argument("unknown option " + arg);
    }
    const FontFace face{std::string(argv[1])};
    const Font font = face.font();
    const Shaper shaper{face, location};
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
