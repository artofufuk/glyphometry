#include <glyphometry/font.hpp>
#include <glyphometry/ink_verifier.hpp>

#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#endif

namespace {
using namespace glyphometry;
using boost::multiprecision::cpp_int;

constexpr auto usage =
    "glyphometry-ink left.ttf gid right.ttf gid [options]\n"
    "  select each glyph by numeric id or Unicode scalar such as U+20BA\n"
    "  --window xmin ymin xmax ymax  clip in left design units\n"
    "  --width number                maximum area interval width (default 1/1024)\n"
    "  --min-iou number              require an IoU at or above this value\n"
    "  --exact                       print rational endpoints\n"
    "  --proof                       write a canonical certificate to stdout\n"
    "  --replay file                 check a certificate against the selected outlines and window\n"
    "numbers accept integers, decimal fractions and ratios such as 97/100\n"
    "exit codes: 0 success, 1 below threshold, 2 error, 3 unresolved\n";

std::uint32_t integer(std::string_view s, int base) {
    std::uint32_t value{};
    const auto end = s.data() + s.size();
    const auto read = std::from_chars(s.data(), end, value, base);
    if (read.ec != std::errc{} || read.ptr != end)
        throw std::invalid_argument("invalid glyph selector");
    return value;
}

Outline select(const Font &font, std::string_view s) {
    if (s.starts_with("U+")) {
        const auto cp = integer(s.substr(2), 16);
        if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            throw std::invalid_argument("invalid Unicode scalar");
        const auto it = font.mappings().find({cp});
        if (it == font.mappings().end())
            throw std::invalid_argument("missing Unicode mapping");
        return font.outline(it->second);
    }
    const auto id = integer(s, 10);
    if (id >= font.glyph_count())
        throw std::invalid_argument("glyph id out of range");
    return font.outline(static_cast<GlyphId>(id));
}

cpp_int digits(std::string_view s) {
    if (s.empty())
        throw std::invalid_argument("expected digits");
    cpp_int n{};
    for (const auto ch : s) {
        if (ch < '0' || ch > '9')
            throw std::invalid_argument("expected decimal digits");
        n = 10 * n + (ch - '0');
    }
    return n;
}

Rational number(std::string_view s) {
    if (s.size() > 100)
        throw std::invalid_argument("numeric argument too long");
    const bool negative = s.starts_with('-');
    if (negative)
        s.remove_prefix(1);
    const auto pos = s.find_first_of("./");
    cpp_int n = digits(s.substr(0, pos)), d = 1;
    if (pos != s.npos) {
        const auto tail = s.substr(pos + 1);
        if (s[pos] == '/') {
            d = digits(tail);
            if (!d)
                throw std::invalid_argument("zero denominator");
        } else {
            for (std::size_t i = 0; i < tail.size(); ++i)
                d *= 10;
            n = n * d + digits(tail);
        }
    }
    return Rational(negative ? -n : n, d);
}

struct Args {
    InkOptions options;
    std::optional<Rational> threshold;
    bool exact{}, proof{};
    const char *file{};
};

Args parse(int argc, char **argv) {
    Args args;
    bool width = false;
    for (int i = 5; i < argc; ++i) {
        const std::string_view key = argv[i];
        auto next = [&]() {
            if (++i >= argc)
                throw std::invalid_argument("missing option value");
            return argv[i];
        };
        if (key == "--window" && !args.options.window)
            args.options.window = InkWindow{number(next()), number(next()), number(next()), number(next())};
        else if (key == "--width" && !width) {
            width = true;
            args.options.max_area_width = number(next());
        } else if (key == "--min-iou" && !args.threshold) {
            args.threshold = number(next());
            if (*args.threshold < 0 || *args.threshold > 1)
                throw std::invalid_argument("IoU threshold must be in [0,1]");
        } else if (key == "--exact" && !args.exact)
            args.exact = true;
        else if (key == "--proof" && !args.proof)
            args.proof = true;
        else if (key == "--replay" && !args.file)
            args.file = next();
        else
            throw std::invalid_argument("unknown or repeated option");
    }
    if (args.file && (args.proof || args.exact || width || args.threshold))
        throw std::invalid_argument("replay accepts only a window");
    if (args.proof && (args.exact || args.threshold))
        throw std::invalid_argument("proof output accepts only a window and width");
    return args;
}

std::string read_proof(const char *file) {
    std::ifstream in(file, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot open proof");
    std::string bytes(4 * 1024 * 1024 + 1, '\0');
    in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (in.bad() || !in.eof())
        throw std::runtime_error("unreadable proof or size over 4 MiB");
    bytes.resize(static_cast<std::size_t>(in.gcount()));
    return bytes;
}

// Nonnegative bounds. Round each endpoint away from the interval's
// interior in integer arithmetic, including when both endpoints are equal.
std::string decimal(const Rational &x, bool up) {
    constexpr int scale = 1'000'000'000;
    const cpp_int n = numerator(x) * scale, d = denominator(x);
    cpp_int scaled = n / d;
    if (up && n % d != 0)
        ++scaled;
    auto out = scaled.str();
    if (out.size() <= 9)
        out.insert(0, 10 - out.size(), '0');
    out.insert(out.size() - 9, ".");
    while (out.back() == '0')
        out.pop_back();
    if (out.back() == '.')
        out.pop_back();
    return out;
}

int report(const InkCertificate &proof, const Args &args, bool met) {
    if (args.proof) {
#ifdef _WIN32
        if (_setmode(_fileno(stdout), _O_BINARY) == -1)
            throw std::runtime_error("cannot set binary output");
#endif
        std::cout << encode_ink(proof);
        return met ? 0 : 3;
    }
    auto show = [&](const char *name, const MeasureInterval &bounds) {
        std::cout << name << "  [" << (args.exact ? bounds.lower.str() : decimal(bounds.lower, false)) << ", "
                  << (args.exact ? bounds.upper.str() : decimal(bounds.upper, true)) << "]\n";
    };
    std::cout << "area in squared left design units\n";
    show("left", proof.area(RegionOp::left));
    show("right", proof.area(RegionOp::right));
    show("shared", proof.area(RegionOp::intersection));
    show("union", proof.area(RegionOp::set_union));
    show("added", proof.area(RegionOp::added));
    show("removed", proof.area(RegionOp::removed));
    show("changed", proof.area(RegionOp::symmetric_difference));
    show("iou", proof.iou());
    show("dice", proof.dice());
    std::cout << "leaves  " << proof.depths.size() << "\nreplay  verified\n";
    if (args.threshold) {
        switch (proof.min_iou(*args.threshold)) {
        case InkDecision::pass:
            std::cout << "threshold  pass\n";
            return 0;
        case InkDecision::fail:
            std::cout << "threshold  fail\n";
            return 1;
        case InkDecision::undecided:
            std::cout << "threshold  undecided\n";
            return 3;
        }
    }
    return met ? 0 : 3;
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << usage;
        return 0;
    }
    if (argc < 5) {
        std::cerr << usage;
        return 2;
    }
    try {
        const auto args = parse(argc, argv);
        const auto a = select(Font(argv[1]), argv[2]), b = select(Font(argv[3]), argv[4]);
        if (args.file) {
            const auto verdict = verification::verify_ink_json(a, b, read_proof(args.file), args.options.window);
            if (!verdict.accepted)
                throw std::runtime_error(verdict.reason);
            std::cout << "verified\n";
            return 0;
        }
        const auto result = compare_ink(a, b, args.options);
        if (!result.certificate) {
            if (result.status == InkStatus::limit) {
                std::cerr << "ink measurement budget exhausted\n";
                return 3;
            }
            throw std::invalid_argument("invalid window, width or outline");
        }
        const auto verdict = verification::verify_ink(a, b, *result.certificate, args.options.window);
        if (!verdict.accepted)
            throw std::runtime_error(verdict.reason);
        if (!result.target_met)
            std::cerr << "area width target not reached\n";
        const int status = report(*result.certificate, args, result.target_met);
        std::cout.flush();
        if (!std::cout)
            throw std::runtime_error("output error");
        return status;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
