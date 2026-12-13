#include "tools.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
namespace fs = std::filesystem;
namespace j = boost::json;
using namespace glyphometry::mcp;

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
void export_report(const Fonts &fonts, const fs::path &path, const fs::path &out) {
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
    const auto report = run(fonts, {name.data(), name.size()}, o.at("arguments").as_object(), {});
    if (!fs::create_directory(out))
        throw std::runtime_error("Choose a new output directory");
    const auto json = j::serialize(report.fields) + "\n";
    write(out / "report.json", json.data(), json.size());
    if (!report.markdown.empty())
        write(out / "report.md", report.markdown.data(), report.markdown.size());
    if (!report.ttf.empty())
        write(out / "font.ttf", reinterpret_cast<const char *>(report.ttf.data()), report.ttf.size());
}
} // namespace

int main(int argc, char **argv) try {
    Fonts fonts;
    fs::path request, out;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (option == "--help") {
            std::cout << "glyphometry-mcp [--font alias=path]... [--request tool.json --out new-directory]\n";
            return 0;
        }
        if (++i == argc)
            throw std::invalid_argument("Missing option value");
        if (option == "--font")
            bind_font(fonts, argv[i]);
        else if (option == "--request" && request.empty() && *argv[i])
            request = argv[i];
        else if (option == "--out" && out.empty() && *argv[i])
            out = argv[i];
        else
            throw std::invalid_argument("Invalid or duplicate option");
    }
    if (!request.empty() || !out.empty()) {
        if (request.empty() || out.empty())
            throw std::invalid_argument("Use --request and --out together");
        export_report(fonts, request, out);
        return 0;
    }
    std::cin.tie(nullptr);
    return serve(std::cin, std::cout, catalogue(), [&](std::string_view name, const j::object &args,
                                                       std::stop_token stop) {
        return result(run(fonts, name, args, stop));
    });
} catch (const std::exception &e) {
    std::cerr << "glyphometry-mcp: " << e.what() << '\n';
    return 1;
}
