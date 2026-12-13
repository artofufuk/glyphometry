#include "bridge.hpp"
#include "sha256.hpp"

#include <fstream>
#include <sstream>

namespace glyphometry::mcp {
namespace {
constexpr std::string_view alphabet = "0123456789abcdef";
}

std::string read_bytes(const std::filesystem::path &path, std::size_t limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    check(size > 0 && size <= static_cast<std::streamoff>(limit), "Input missing, empty or over size limit");
    std::string data(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    file.read(data.data(), static_cast<std::streamsize>(size));
    check(file.good() && file.peek() == std::char_traits<char>::eof() && !file.bad(), "Incomplete or changing input");
    return data;
}

std::string hex_key(const tyq::PublicKey &key) {
    std::string out;
    for (auto b : key) {
        out.push_back(alphabet[b >> 4]);
        out.push_back(alphabet[b & 15]);
    }
    return out;
}

tyq::VerifiedFont open_tyq(const std::filesystem::path &path, std::string_view trust) {
    check(trust.size() == 62 || (trust.size() == 127 && trust[62] == '@'),
          "Supply a tyq1 address optionally followed by @ and a release SHA-256");
    const auto key = tyq::parse_address(trust.substr(0, 62));
    const auto digest = trust.size() == 62 ? std::string_view{} : trust.substr(63);
    check(digest.find_first_not_of(alphabet) == digest.npos, "Expected a lowercase SHA-256 release digest");
    const auto data = read_bytes(path, tyq::max_publication_bytes);
    return tyq::VerifiedFont::open({reinterpret_cast<const std::uint8_t *>(data.data()), data.size()},
        key, digest);
}

j::object describe(const tyq::VerifiedFont &font) {
    const auto &p = font.program();
    j::array pairs;
    for (std::size_t i = 0; i < p.pairs.size(); ++i) {
        const auto &r = p.pairs[i];
        const auto &b = font.bounds()[i];
        j::array controls;
        for (int n : r.controls)
            controls.emplace_back(n);
        pairs.push_back(j::object{{"left", r.left}, {"right", r.right}, {"controls", std::move(controls)},
            {"minimumGap", r.minimum_gap}, {"least", b.least}, {"greatest", b.greatest},
            {"horizontalLower", b.clearance_lower.str()}});
    }
    return {{"format", "tyq/1"}, {"publicKey", hex_key(font.signer())}, {"publisher", tyq::address(font.signer())},
        {"publicationSha256", font.sha256()}, {"releasePinned", font.release_pinned()}, {"parentSha256", font.parent_sha256()},
        {"firstPpem", p.first_ppem}, {"lastPpem", p.last_ppem}, {"rules", std::move(pairs)}};
}

Report instantiate(const tyq::VerifiedFont &font, std::uint32_t ppem64) {
    auto instance = font.render(ppem64);
    Report out;
    out.fields = describe(font);
    out.fields["ppem64"] = ppem64;
    out.fields["sha256"] = detail::sha256(instance.ttf);
    std::ostringstream doc;
    doc << "# tyq instance\n\n~~~text\npublication " << font.sha256()
        << "\nparent      " << (font.parent_sha256().empty() ? "root" : font.parent_sha256())
        << "\ntrust       " << (font.release_pinned() ? "publisher and release digest" : "publisher")
        << "\npublisher   " << tyq::address(font.signer()) << "\nppem        " << ppem64 << "/64\n"
        << "ttf         " << string(out.fields.at("sha256")) << "\n\nleft    right   adjustment   clearance lower bound (instance / all sizes)\n";
    for (std::size_t i = 0; i < instance.pairs.size(); ++i) {
        const auto &pair = instance.pairs[i];
        const auto &bound = font.bounds().at(i);
        const Rational lower = bound.clearance_lower + (pair.adjustment - bound.least);
        auto &rule = out.fields.at("rules").as_array().at(i).as_object();
        rule["adjustment"] = pair.adjustment;
        rule["instanceHorizontalLower"] = lower.str();
        doc << label(pair.left) << "  " << label(pair.right) << "  " << pair.adjustment
            << "   " << lower.str() << " / " << bound.clearance_lower.str() << '\n';
    }
    doc << "~~~\n\nThe signature covers the publication. Check the derived TTF against it at the same size.\n";
    out.markdown = doc.str();
    out.ttf = std::move(instance.ttf);
    return out;
}

void Publications::bind(std::string_view binding, std::string_view trust) {
    const auto split = binding.find('=');
    const std::string alias(binding.substr(0, split));
    check(split != std::string_view::npos && split && split <= 48 && split + 1 < binding.size() && fonts_.size() < 4 &&
          alias.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos &&
          !fonts_.contains(alias), "Expected up to four distinct TYQ alias=path bindings");
    fonts_.emplace(alias, open_tyq(std::string(binding.substr(split + 1)), trust));
}

void Publications::advertise(j::array &tools) const {
    if (fonts_.empty())
        return;
    const j::object flags{{"readOnlyHint", true}, {"openWorldHint", false}, {"destructiveHint", false}};
    j::object input{{"type", "object"}, {"properties", j::object{}}, {"additionalProperties", false}};
    tools.push_back(j::object{{"name", "list_tyq"}, {"description", "List operator-verified signed font programs and size domains."},
        {"inputSchema", input}, {"annotations", flags}});
    j::array names;
    for (const auto &entry : fonts_)
        names.emplace_back(entry.first);
    input["properties"] = j::object{{"publication", j::object{{"type", "string"}, {"enum", names}}},
        {"ppem64", j::object{{"type", "integer"}, {"minimum", 64}, {"maximum", 262144}}}};
    input["required"] = j::array{"publication", "ppem64"};
    tools.push_back(j::object{{"name", "render_tyq"},
        {"description", "Return a static TrueType instance and verified pair bounds. Multiply pixels per em by 64. Check the signed domain with list_tyq."},
        {"inputSchema", input}, {"annotations", flags}});
}

std::optional<Report> Publications::call(std::string_view name, const j::object &args) const {
    if (fonts_.empty())
        return {};
    if (name == "list_tyq") {
        fields(args, {});
        j::array rows;
        for (const auto &[alias, font] : fonts_) {
            auto row = describe(font);
            row["publication"] = alias;
            rows.push_back(std::move(row));
        }
        return Report{{{"publications", std::move(rows)}}, {}, {}};
    }
    if (name == "render_tyq") {
        fields(args, {"publication", "ppem64"});
        const auto it = fonts_.find(string(args.at("publication")));
        check(it != fonts_.end(), "Unknown signed publication");
        auto report = instantiate(it->second, index(args.at("ppem64"), 262144));
        report.fields["publication"] = it->first;
        return report;
    }
    return {};
}
} // namespace glyphometry::mcp
