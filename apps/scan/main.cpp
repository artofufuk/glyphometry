#include "report.hpp"
#ifdef GLYPHOMETRY_CLI_SHAPES
#include "shapes.hpp"
#endif

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::cli;

constexpr std::string_view help = "glyphometry " GLYPHOMETRY_VERSION_STRING R"(

Usage:
)"
#ifdef GLYPHOMETRY_CLI_SHAPES
    R"(  glyphometry find FONT GLYPH [SEARCH_FONT] [--json]
  glyphometry match FONT GLYPH FONT GLYPH [--proof DIRECTORY] [--json]
  glyphometry shapes FONT [--json]
)"
#endif
    R"(  glyphometry scan OLD NEW [-o REPORT.json] [--ci]
  glyphometry --glyph NAME OLD NEW [--witness X Y]
  glyphometry --paths OLD.json NEW.json [--witness X Y]
  glyphometry --version

A glyph can be selected by stored name or Unicode value such as U+20BA.
Coordinates may be integers, decimals or fractions. Scan writes JSON to stdout by default.
)";

constexpr std::string_view scan_help =
    R"(glyphometry scan OLD NEW [-o REPORT.json] [--ci]

Scan all glyphs and preferred Unicode mappings in two font builds.
-o, --output PATH     Write JSON to a file instead of stdout.
--ci                  Exit 0 for a complete equal comparison, 1 for confirmed
                      changes, 2 for an input/output error, and 3 when only
                      inconclusive or unpaired entries remain.
)";

GlyphId select_glyph(const Font &font, const std::string &name) {
    if (name.starts_with("U+")) {
        std::string_view value(name.data() + 2, name.size() - 2);
        std::uint32_t scalar{};
        auto parsed = std::from_chars(value.data(), value.data() + value.size(), scalar, 16);
        if (value.empty() || value.size() > 6 || parsed.ec != std::errc{} ||
            parsed.ptr != value.data() + value.size() || scalar > 0x10ffff ||
            (scalar >= 0xd800 && scalar <= 0xdfff))
            throw std::invalid_argument("Invalid Unicode value: " + name);
        auto it = font.mappings().find({scalar});
        if (it == font.mappings().end())
            throw std::invalid_argument("No mapping for " + name);
        return it->second;
    }
    auto it = std::find(font.names().begin(), font.names().end(), name);
    if (it == font.names().end())
        throw std::invalid_argument("Unknown glyph: " + name);
    if (std::find(it + 1, font.names().end(), name) != font.names().end()) {
        throw std::invalid_argument("Ambiguous glyph name: " + name);
    }
    return static_cast<GlyphId>(it - font.names().begin());
}

Outline read_glyph(const fs::path &path, const std::string &name) {
    Font font(path);
    if (!font.limitation().empty())
        throw Unsupported(font.limitation());
    return font.outline(select_glyph(font, name));
}

struct Options {
    bool batch = false, ci = false, paths = false;
    std::optional<std::string> glyph;
    std::optional<fs::path> json_file;
    std::vector<fs::path> inputs;
    std::vector<std::pair<std::string, std::string>> witnesses;
};

Options parse_options(const std::vector<std::string> &args) {
    Options parsed;
    parsed.batch = !args.empty() && args[0] == "scan";
    bool flags = true;
    for (std::size_t i = parsed.batch ? 1 : 0; i < args.size(); ++i) {
        const auto &token = args[i];
        auto next = [&]() -> const std::string & {
            if (i + 1 >= args.size())
                throw std::invalid_argument("Missing argument for " + token);
            return args[++i];
        };
        if (flags && token == "--") {
            flags = false;
        } else if (!flags || !token.starts_with('-')) {
            parsed.inputs.emplace_back(token);
        } else if (parsed.batch && (token == "-o" || token == "--output")) {
            parsed.json_file = next();
        } else if (parsed.batch && token == "--ci") {
            parsed.ci = true;
        } else if (!parsed.batch && token == "--glyph") {
            parsed.glyph = next();
        } else if (!parsed.batch && token == "--paths") {
            parsed.paths = true;
        } else if (!parsed.batch && token == "--witness") {
            std::string x = next();
            std::string y = next();
            parsed.witnesses.push_back({std::move(x), std::move(y)});
        } else {
            throw std::invalid_argument("Unknown option: " + token);
        }
    }
    if (parsed.inputs.size() != 2)
        throw std::invalid_argument("Supply two input files");
    if (!parsed.batch && parsed.paths == parsed.glyph.has_value()) {
        throw std::invalid_argument("Select one of --glyph or --paths");
    }
    return parsed;
}

bool same_file(const fs::path &a, const fs::path &b) {
    if (a == b)
        return true;
    return fs::exists(a) && fs::exists(b) && fs::equivalent(a, b);
}

fs::path report_destination(const Options &opts) {
    auto path = fs::weakly_canonical(fs::absolute(*opts.json_file));
    if (!fs::is_directory(path.parent_path()) || (fs::exists(path) && !fs::is_regular_file(path)))
        throw std::invalid_argument("Invalid report destination: " + path.string());
    for (const auto &input : opts.inputs) {
        if (same_file(path, fs::weakly_canonical(input)))
            throw std::invalid_argument("Report destination must differ from both inputs");
    }
    return path;
}

class StagedFile {
    fs::path dest_, stage_;

  public:
    explicit StagedFile(const fs::path &destination) : dest_(destination) {
        std::random_device random;
        for (int tries = 0; tries < 32; ++tries) {
            stage_ = dest_.parent_path() /
                     (".glyphometry-" + std::to_string(random()) + "-" + std::to_string(random()));
            if (fs::create_directory(stage_))
                return;
        }
        throw std::runtime_error("Cannot create report staging directory");
    }
    StagedFile(const StagedFile &) = delete;
    StagedFile &operator=(const StagedFile &) = delete;
    ~StagedFile() {
        std::error_code ec;
        fs::remove_all(stage_, ec);
    }
    void write(const std::string &data) {
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(stage_ / "new", std::ios::binary);
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
        file.close();
        fs::rename(stage_ / "new", dest_);
    }
};

int batch(const Options &opts) {
    std::optional<fs::path> destination;
    if (opts.json_file)
        destination = report_destination(opts);
    auto result = scan(opts.inputs[0], opts.inputs[1]);
    std::string machine = json::serialize(result) + "\n";
    if (destination) {
        StagedFile output(*destination);
        output.write(machine);
        const auto &s = result.at("summary").as_object();
        std::cerr << result.at("status").as_string().c_str() << ": " << s.at("equal") << " equal, "
                  << s.at("different") << " different, " << s.at("inconclusive") << " inconclusive; "
                  << s.at("unpaired_left") << " / " << s.at("unpaired_right") << " unpaired; +"
                  << s.at("added_mappings") << " / -" << s.at("removed_mappings") << " mappings.\n";
    } else {
        std::cout << machine;
        if (!std::cout)
            throw std::runtime_error("Cannot write JSON to stdout");
    }
    if (!opts.ci)
        return 0;
    const auto &status = result.at("status");
    return status == "changed" ? 1 : status == "incomplete" ? 3 : 0;
}

int single(const Options &opts) {
    Result result;
    try {
        auto read = [&](const fs::path &p) {
            return opts.paths ? read_outline(p) : read_glyph(p, *opts.glyph);
        };
        Outline left = read(opts.inputs[0]);
        Outline right = read(opts.inputs[1]);
        std::vector<Point> witnesses;
        for (const auto &[x, y] : opts.witnesses) {
            witnesses.push_back({parse_rational(x), parse_rational(y)});
        }
        result = compare(left, right, witnesses);
    } catch (const Unsupported &e) {
        result = {"inconclusive", "unsupported", e.what(), {}, {}, {}};
    }
    auto doc = decision_json(result);
    doc["schema"] = 1;
    doc["scope"] = "regularized_nonzero_fill";
    std::cout << json::serialize(doc) << '\n';
    if (!std::cout)
        throw std::runtime_error("Cannot write JSON to stdout");
    return 0;
}
}

int main(int argc, char **argv) {
    try {
        std::vector<std::string> args(argv + 1, argv + argc);
#ifdef GLYPHOMETRY_CLI_SHAPES
        if (!args.empty() && (args.front()=="match" || args.front()=="find" || args.front()=="shapes"))
            return shapes(args);
#endif
        if (args.size() == 1 && args[0] == "--version") {
            std::cout << GLYPHOMETRY_VERSION_STRING << '\n';
            return 0;
        }
        if (std::find(args.begin(), args.end(), "--help") != args.end() ||
            std::find(args.begin(), args.end(), "-h") != args.end()) {
            std::cout << (!args.empty() && args[0] == "scan" ? scan_help : help);
            return 0;
        }
        auto opts = parse_options(args);
        return opts.batch ? batch(opts) : single(opts);
    } catch (const std::exception &e) {
        std::cerr << "Input/output error: " << e.what() << '\n';
        return 2;
    }
}
