#include <glyphometry/font.hpp>
#include <glyphometry/section.hpp>

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;

template <class T> T integer(std::string_view text) {
    T value{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end)
        throw std::invalid_argument("expected an in-range decimal integer");
    return value;
}

void print(const Section &section) {
    std::cout << "begin  end  left_winding  right_winding\n";
    for (const auto &run : section.runs)
        std::cout << run.begin << "  " << run.end << "  " << run.left_winding << "  " << run.right_winding << '\n';
    std::cout << "\nlength in probe coordinates\n";
    const auto report = [&](const char *name, RegionOp op) {
        const auto &length = section.length(op);
        std::cout << name << "  [" << length.lower << ", " << length.upper << "]\n";
    };
    report("left", RegionOp::left);
    report("right", RegionOp::right);
    report("added", RegionOp::added);
    report("removed", RegionOp::removed);
    report("changed", RegionOp::symmetric_difference);
    std::cout << "uncertainty  " << section.uncertainty << '\n';
}

const char *message(SectionStatus status) {
    switch (status) {
    case SectionStatus::invalid_input:
        return "invalid outline or zero direction";
    case SectionStatus::incompatible_frame:
        return "incompatible coordinate frames or units per em";
    case SectionStatus::coincident:
        return "probe runs along an edge, choose another origin or direction";
    case SectionStatus::limit:
        return "measurement budget exhausted";
    case SectionStatus::cancelled:
        return "measurement cancelled";
    case SectionStatus::bounded:
        return "bounded";
    }
    return "unknown status";
}
} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "glyphometry-section left.ttf gid right.ttf gid x y dx dy\n"
                     "compare fills on (x, y) + s * (dx, dy) using integer arguments\n";
        return 0;
    }
    if (argc != 9) {
        std::cerr << "usage: glyphometry-section left.ttf gid right.ttf gid x y dx dy\n";
        return 2;
    }
    try {
        const Point origin{integer<int>(argv[5]), integer<int>(argv[6])};
        const Point direction{integer<int>(argv[7]), integer<int>(argv[8])};
        const auto a = Font(argv[1]).outline(integer<GlyphId>(argv[2]));
        const auto b = Font(argv[3]).outline(integer<GlyphId>(argv[4]));
        const auto result = compare_section(a, b, origin, direction);
        if (!result.section) {
            std::cerr << message(result.status) << '\n';
            return 1;
        }
        print(*result.section);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
