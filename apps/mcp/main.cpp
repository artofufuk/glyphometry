#include "design.hpp"
#ifdef GLYPHOMETRY_TYQ
#include "bridge.hpp"
#endif
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
namespace fs = std::filesystem;
namespace j = boost::json;
using namespace glyphometry::mcp;

bool direct_export(std::string_view name) {
    return name == "export_design" || name == "build_font" || name == "run_recipe";
}

void bind_font(Fonts &fonts, const std::string &binding) {
    const auto split = binding.find('=');
    const auto alias = binding.substr(0, split);
    constexpr auto allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";
    if (split == std::string::npos || !split || split > 48 || split + 1 == binding.size() ||
        alias.find_first_not_of(allowed) != std::string::npos || fonts.contains(alias) || fonts.size() >= 16)
        throw std::invalid_argument("Expected up to 16 distinct --font alias=path bindings");
    fonts.try_emplace(alias, fs::path(binding.substr(split + 1)));
}

void write(const fs::path &path, const char *data, std::size_t n) {
    std::ofstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.open(path, std::ios::binary);
    stream.write(data, static_cast<std::streamsize>(n));
    stream.close();
}

// File access belongs to the local operator. A protocol request can
// neither name a file nor enter this code path.
template<class Dispatch>
Report request_file(const Dispatch &dispatch, const fs::path &path, bool startup) {
    std::ifstream input(path, std::ios::binary);
    std::string data(1024 * 1024 + 1, '\0');
    input.read(data.data(), static_cast<std::streamsize>(data.size()));
    if (input.bad() || !input.eof() || !input.gcount())
        throw std::runtime_error("Expected a readable request file up to 1 MiB");
    data.resize(static_cast<std::size_t>(input.gcount()));
    j::parse_options opts{};
    opts.max_depth = 32;
    const auto request = j::parse(data, {}, opts);
    const auto &o = request.as_object();
    if (o.size() != 2 || !o.if_contains("name") || !o.if_contains("arguments"))
        throw std::invalid_argument("Expected a tool name and arguments");
    const auto &name = o.at("name").as_string();
    if (startup && name != "open_design")
        throw std::invalid_argument("Expected a saved open_design project");
    return dispatch({name.data(), name.size()}, o.at("arguments").as_object(), {});
}

void export_report(const Report &report, const fs::path &out) {
    if (!fs::create_directory(out))
        throw std::runtime_error("Choose a new output directory");
    const auto json = j::serialize(report.fields) + "\n";
    write(out / "report.json", json.data(), json.size());
    if (!report.markdown.empty())
        write(out / "report.md", report.markdown.data(), report.markdown.size());
    if (!report.ufo.empty())
        write(out / "source.ufoz", reinterpret_cast<const char *>(report.ufo.data()), report.ufo.size());
    if (!report.project.empty())
        write(out / "project.json", report.project.data(), report.project.size());
    if (!report.png.empty())
        write(out / "proof.png", reinterpret_cast<const char *>(report.png.data()), report.png.size());
    if (!report.svg.empty())
        write(out / "proof.svg", report.svg.data(), report.svg.size());
    if (!report.ttf.empty())
        write(out / "font.ttf", reinterpret_cast<const char *>(report.ttf.data()), report.ttf.size());
}

constexpr auto help =
    "glyphometry-mcp --describe  Print the active tool and prompt catalogue as JSON.\n"
    "glyphometry-mcp --require-preflight  Only export_checked can return design files.\n"
    "glyphometry-mcp [--font alias=path]... [--project project.json] [--request tool.json --out new-directory]\n"
#ifdef GLYPHOMETRY_TYQ
    "Optional signed fonts: --tyq alias=path tyq1Address[@sha256]\n"
    "Fixed PNG and owner only: --proof-only STAMPED_FONT tyq1Address[@sha256] TEXT\n"
    "Dual approval: --approved-preview FONT CHECKPOINT TICKET PROOF.gmp TEXT\n"
#endif
    ;

struct Options {
    bool help = false, describe = false;
    bool checked = false; // Only export_checked returns design files.
    Profile profile = Profile::studio;
    fs::path request, out, project;
    Fonts fonts;
#ifdef GLYPHOMETRY_TYQ
    Publications publications;
    std::optional<ProofOnly> restricted;
#endif
};

void parse_options(Options &o, int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (option == "--help") {
            o.help = true;
            return;
        }
        if (option == "--require-preflight" && !o.checked) {
            o.checked = true;
            continue;
        }
        if (option == "--describe" && !o.describe) {
            o.describe = true;
            continue;
        }
        if (++i == argc)
            throw std::invalid_argument("Missing option value");
        if (option == "--font")
            bind_font(o.fonts, argv[i]);
#ifdef GLYPHOMETRY_TYQ
        else if (option == "--approved-preview" && !o.restricted && i + 4 < argc) {
            o.restricted.emplace(argv[i], argv[i + 1], argv[i + 2], argv[i + 3], argv[i + 4]);
            o.profile = Profile::approved_preview;
            i += 4;
        } else if (option == "--proof-only" && !o.restricted && i + 2 < argc) {
            o.restricted.emplace(argv[i], argv[i + 1], argv[i + 2]);
            o.profile = Profile::proof_only;
            i += 2;
        } else if (option == "--tyq") {
            if (i + 1 >= argc)
                throw std::invalid_argument("Supply a trusted key after the TYQ binding");
            o.publications.bind(argv[i], argv[i + 1]);
            o.profile = Profile::publications;
            ++i;
        }
#endif
        else if (option == "--project" && o.project.empty() && *argv[i])
            o.project = argv[i];
        else if (option == "--request" && o.request.empty() && *argv[i])
            o.request = argv[i];
        else if (option == "--out" && o.out.empty() && *argv[i])
            o.out = argv[i];
        else
            throw std::invalid_argument("Invalid or duplicate option");
    }
}

// The options that cannot be used together, and the profile they select.
void check_options(Options &o) {
#ifdef GLYPHOMETRY_TYQ
    if (o.restricted && (!o.project.empty() || !o.fonts.empty() || !o.publications.empty()))
        throw std::invalid_argument("Use a restricted preview without project, font or TYQ bindings");
#endif
    if (o.checked) {
        if (o.profile != Profile::studio)
            throw std::invalid_argument("Use --require-preflight only with an editable studio");
        o.profile = Profile::checked;
    }
}

j::array active_tools(const Options &o) {
#ifdef GLYPHOMETRY_TYQ
    if (o.restricted)
        return o.restricted->tools();
#endif
    auto tools = catalogue();
#ifdef GLYPHOMETRY_TYQ
    o.publications.advertise(tools);
#endif
    if (o.checked) {
        for (auto it = tools.begin(); it != tools.end();) {
            if (direct_export(string(it->as_object().at("name"))))
                it = tools.erase(it);
            else
                ++it;
        }
    }
    return tools;
}
} // namespace

int main(int argc, char **argv) try {
    Options o;
    parse_options(o, argc, argv);
    if (o.help) {
        std::cout << help;
        return 0;
    }
    check_options(o);
    if (o.describe) {
        if (!o.request.empty() || !o.out.empty() || !o.project.empty())
            throw std::invalid_argument("Use --describe without a project, request or output path");
        std::cout << j::serialize(describe_server(active_tools(o), o.profile)) << '\n';
        return 0;
    }
    Studio studio(o.fonts);
    const auto dispatch = [&](std::string_view name, const j::object &args, std::stop_token stop) {
        if (o.checked && direct_export(name))
            throw std::invalid_argument("Use preflight_export and export_checked in this studio");
#ifdef GLYPHOMETRY_TYQ
        if (o.restricted)
            return o.restricted->call(name, args);
        if (auto report = o.publications.call(name, args))
            return std::move(*report);
#endif
        return studio.call(name, args, stop);
    };
    if (!o.project.empty())
        request_file(dispatch, o.project, true);
    if (!o.request.empty() || !o.out.empty()) {
        if (o.request.empty() || o.out.empty())
            throw std::invalid_argument("Use --request and --out together");
        export_report(request_file(dispatch, o.request, false), o.out);
        return 0;
    }
    std::cin.tie(nullptr);
    return serve(std::cin, std::cout, active_tools(o), [&](std::string_view name, const j::object &args, std::stop_token stop) {
        return result(dispatch(name, args, stop));
    }, o.profile);
} catch (const std::exception &e) {
    std::cerr << "glyphometry-mcp: " << e.what() << '\n';
    return 1;
}
