#include "report.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <set>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::cli;

constexpr std::string_view help = "glyphometry " GLYPHOMETRY_VERSION_STRING R"(

Usage:
  glyphometry scan OLD NEW [-o REPORT.json] [--html REPORT.html] [--ci]
  glyphometry --glyph NAME OLD NEW [--witness X Y]
  glyphometry --paths OLD.json NEW.json [--witness X Y]
  glyphometry --version

A glyph can be selected by stored name or Unicode value such as U+20BA.
Coordinates may be integers, decimals or fractions. JSON defaults to stdout.
)";

constexpr std::string_view scan_help =
    R"(glyphometry scan OLD NEW [-o REPORT.json] [--html REPORT.html] [--ci]

Scan all glyphs and preferred Unicode mappings in two font builds.
-o, --output PATH     Write JSON to a file instead of stdout.
--html PATH           Write an offline review with up to 24 outline previews.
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
    std::optional<fs::path> json_file, html_file;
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
        } else if (parsed.batch && token == "--html") {
            parsed.html_file = next();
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

void check_destinations(const Options &opts) {
    std::vector<fs::path> seen;
    for (const auto &input : opts.inputs)
        seen.push_back(fs::weakly_canonical(input));
    for (const auto &dest : {opts.json_file, opts.html_file}) {
        if (!dest)
            continue;
        auto path = fs::weakly_canonical(fs::absolute(*dest));
        if (!fs::is_directory(path.parent_path()) || (fs::exists(path) && !fs::is_regular_file(path))) {
            throw std::invalid_argument("Invalid report destination: " + path.string());
        }
        for (const auto &other : seen) {
            if (same_file(path, other))
                throw std::invalid_argument("Reports must differ from each other and both inputs");
        }
        seen.push_back(std::move(path));
    }
}

class StagedFile {
    fs::path dest_, stage_;
    bool existed_ = false, committed_ = false, preserve_backup_ = false;

  public:
    explicit StagedFile(const fs::path &destination)
        : dest_(fs::weakly_canonical(fs::absolute(destination))) {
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
        if (!preserve_backup_) {
            std::error_code ec;
            fs::remove_all(stage_, ec);
        }
    }
    void prepare(const std::string &data) {
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(stage_ / "new", std::ios::binary);
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
        file.close();
        existed_ = fs::exists(dest_);
        if (existed_)
            fs::copy_file(dest_, stage_ / "previous");
    }
    void commit() {
        fs::rename(stage_ / "new", dest_);
        committed_ = true;
    }
    void rollback() noexcept {
        if (!committed_)
            return;
        std::error_code ec;
        if (existed_)
            fs::rename(stage_ / "previous", dest_, ec);
        else
            fs::remove(dest_, ec);
        // If restoration failed, leave the original copy available for recovery.
        if (ec) {
            preserve_backup_ = true;
            std::cerr << "Could not restore " << dest_ << ". Staging directory: " << stage_ << '\n';
        }
    }
};

int batch(const Options &opts) {
    check_destinations(opts);
    auto result = scan(opts.inputs[0], opts.inputs[1], opts.html_file.has_value());
    std::string machine = json::serialize(result.report) + "\n";
    std::vector<std::unique_ptr<StagedFile>> outputs;
    auto stage = [&](const fs::path &p, const std::string &content) {
        auto out = std::make_unique<StagedFile>(p);
        out->prepare(content);
        outputs.push_back(std::move(out));
    };
    if (opts.json_file)
        stage(*opts.json_file, machine);
    if (opts.html_file)
        stage(*opts.html_file, html_report(result));
    try {
        for (const auto &output : outputs)
            output->commit();
    } catch (...) {
        for (const auto &output : outputs)
            output->rollback();
        throw;
    }
    if (opts.json_file) {
        auto &s = result.report.at("summary").as_object();
        std::cerr << result.report.at("status").as_string().c_str() << ": " << s.at("equal") << " equal, "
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
    const auto &status = result.report.at("status");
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
