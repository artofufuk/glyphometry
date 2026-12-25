#include "approval_cli.hpp"
#include "bridge.hpp"
#include "crypto.hpp"
#include "input.hpp"
#include "output.hpp"
#include "password.hpp"

#include <charconv>
#include <iostream>
#include <utility>

namespace {
using namespace glyphometry;
namespace g = glyphometry::tyq;
using namespace glyphometry::mcp;

j::object load_json(const char *path, std::size_t limit) {
    j::parse_options options{};
    options.max_depth = 32;
    const auto value = j::parse(g::read_bytes(path, limit), {}, options);
    return object(value);
}

g::Program program(const char *path) {
    const auto o = load_json(path, 65536);
    fields(o, {"firstPpem", "lastPpem", "pairs"});
    g::Program result;
    result.first_ppem = static_cast<std::uint16_t>(index(o.at("firstPpem"), 4096));
    result.last_ppem = static_cast<std::uint16_t>(index(o.at("lastPpem"), 4096));
    for (const auto &value : array(o.at("pairs"), 1, 64)) {
        const auto &r = object(value);
        fields(r, {"left", "right", "minimumGap", "controls"});
        g::PairRule rule;
        rule.left = scalar(r.at("left"));
        rule.right = scalar(r.at("right"));
        rule.minimum_gap = static_cast<std::uint16_t>(index(r.at("minimumGap")));
        const auto &controls = array(r.at("controls"), 4, 4);
        for (unsigned i = 0; i < 4; ++i)
            rule.controls[i] = static_cast<std::int16_t>(number(controls[i], -32768, 32767));
        result.pairs.push_back(rule);
    }
    return result;
}

unsigned size64(std::string_view text) {
    unsigned result = 0;
    const auto end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, result);
    check(error == std::errc{} && ptr == end, "Expected integer size in 1/64 ppem");
    return result;
}

void usage() {
    std::cout <<
        "glyphometry-tyq keygen NEW.tyqkey [--password-stdin]\n"
        "glyphometry-tyq public KEY.tyqkey [--password-stdin]\n"
        "glyphometry-tyq stamp KEY.tyqkey OWNER FONT NEW_FONT [--password-stdin]\n"
        "glyphometry-tyq attest KEY.tyqkey OWNER FONT NEW.gmow [--password-stdin]\n"
        "glyphometry-tyq owner TRUST FONT [FILE.gmow]\n"
        "glyphometry-tyq authority-keygen NEW.gmakey [--password-stdin]\n"
        "glyphometry-tyq authority-public KEY.gmakey [--password-stdin]\n"
        "glyphometry-tyq approve KEY.gmakey PUBLISHER NEW.gma [--previous CHECKPOINT] [--expires UNIX_SECONDS]\n"
        "    (--font FONT | --detached FONT RECORD.gmow)... | --empty [--password-stdin]\n"
        "glyphometry-tyq start-approval PUBLISHER AUTHORITY LIST.gma [NEW_STORE]\n"
        "glyphometry-tyq update-approval STORE NEXT.gma\n"
        "glyphometry-tyq approval-head STORE\n"
        "glyphometry-tyq advance-approval CHECKPOINT NEXT.gma\n"
        "glyphometry-tyq prove CHECKPOINT LIST.gma NEW.gmp FONT [RECORD.gmow]\n"
        "glyphometry-tyq approved CHECKPOINT TICKET PROOF.gmp FONT [RECORD.gmow]\n"
        "glyphometry-tyq publish KEY.tyqkey PROJECT.json PROGRAM.json NEW.tyq [--previous FILE.tyq] [--password-stdin]\n"
        "glyphometry-tyq verify TRUST FILE.tyq\n"
        "glyphometry-tyq chain TRUST ROOT.tyq NEXT.tyq [NEXT.tyq ...]\n"
        "glyphometry-tyq render TRUST FILE.tyq PPEM64 NEW.ttf\n"
        "glyphometry-tyq check TRUST FILE.tyq PPEM64 FILE.ttf\n"
        "CHECKPOINT is a trusted gma1@ value, store:DIRECTORY or guard:MINIMUM:DIRECTORY.\n"
        "Guarded copy verification requires an expiring approval.\n"
        "TRUST is the lowercase tyq1 address optionally followed by @SHA256.\n";
}

void publish(int argc, char **argv, bool pipe) {
    const auto project = load_json(argv[3], 1024 * 1024);
    fields(project, {"name", "arguments"});
    check(string(project.at("name")) == "open_design", "Expected a saved studio project");
    const auto design = read_design(object(project.at("arguments")), true);
    validate_design(design, {});
    auto rules = program(argv[4]);
    const auto encrypted = g::read_bytes(argv[2], g::key_record_size);
    g::Bytes bytes;
    g::PublicKey pub;
    {
        const g::SigningKey key(encrypted, g::Password{}.read(pipe, false));
        pub = key.public_key();
        std::optional<g::VerifiedFont> previous;
        if (argc == 8)
            previous.emplace(open_tyq(argv[7], g::address(pub)));
        bytes = g::publish(design, std::move(rules), pub, [&](auto data) { return key.sign(data); },
                           previous ? &*previous : nullptr);
    }
    const auto verified = g::VerifiedFont::open(bytes, pub);
    g::save(argv[5], bytes.data(), bytes.size());
    std::cout << j::serialize(describe(verified)) << '\n';
}

// stamp writes the record into the font, attest saves it beside the font.
void sign_owner(char **argv, bool pipe) {
    const auto source = g::read_bytes(argv[4], g::max_font_bytes);
    const auto font = bytes_of(source);
    g::PublicKey publisher;
    g::Bytes record;
    {
        const auto encrypted = g::read_bytes(argv[2], g::key_record_size);
        const g::SigningKey key(encrypted, g::Password{}.read(pipe, false));
        publisher = key.public_key();
        record = ownership::issue(font, argv[3], publisher, [&](auto data) { return key.sign(data); });
    }
    const auto trust = g::address(publisher);
    const bool stamp = std::string_view(argv[1]) == "stamp";
    if (stamp)
        record = ownership::embed(font, record, publisher);
    const auto report = stamp ? verify_owner(record, trust) : verify_owner(font, trust, record);
    g::save(argv[5], record.data(), record.size());
    std::cout << j::serialize(report) << '\n';
}

void check_chain(int argc, char **argv) {
    check(argc <= 67, "Expected up to 64 linked publications");
    const std::string_view trust(argv[2]);
    const auto publisher = trust.substr(0, trust.find('@'));
    auto last = open_tyq(argv[3], publisher);
    check(last.parent_sha256().empty(), "The chain must begin with a root");
    j::array path{last.sha256()};
    for (int i = 4; i < argc; ++i) {
        auto next = open_tyq(argv[i], i + 1 == argc ? trust : publisher);
        check(next.follows(last), "Missing, reordered or unrelated publication");
        path.emplace_back(next.sha256());
        last = std::move(next);
    }
    std::cout << j::serialize(j::object{{"publisher", publisher}, {"chain", std::move(path)}}) << '\n';
}
} // namespace

int main(int argc, char **argv) try {
    if (argc <= 1 || std::string_view(argv[1]) == "--help") {
        usage();
        return argc <= 1 ? 1 : 0;
    }
    const std::string_view command(argv[1]);
    const bool pipe = std::string_view(argv[argc-1]) == "--password-stdin";
    if (pipe)
        --argc;
    if (g::approval_command(argc, argv, pipe))
        return 0;
    if (command == "keygen" && argc == 3) {
        const auto key = g::generate_key(g::Password{}.read(pipe, true));
        g::save(argv[2], key.encrypted.data(), key.encrypted.size());
        std::cout << g::address(key.public_key) << '\n';
        return 0;
    }
    if (command == "public" && argc == 3) {
        const auto encrypted = g::read_bytes(argv[2], g::key_record_size);
        std::cout << g::address(g::SigningKey(encrypted, g::Password{}.read(pipe, false)).public_key()) << '\n';
        return 0;
    }
    if (command == "publish" && (argc == 6 || (argc == 8 && std::string_view(argv[6]) == "--previous"))) {
        publish(argc, argv, pipe);
        return 0;
    }
    if ((command == "stamp" || command == "attest") && argc == 6) {
        sign_owner(argv, pipe);
        return 0;
    }
    check(!pipe, "This command does not accept password input");
    if (command == "owner" && (argc == 4 || argc == 5)) {
        const auto source = g::read_bytes(argv[3], g::max_font_bytes);
        const auto record = argc == 5 ? g::read_bytes(argv[4], ownership::record_size) : std::string{};
        std::cout << j::serialize(verify_owner(bytes_of(source), argv[2], bytes_of(record))) << '\n';
        return 0;
    }
    if (command == "chain" && argc >= 5) {
        check_chain(argc, argv);
        return 0;
    }
    if (command == "verify" && argc == 4) {
        std::cout << j::serialize(describe(open_tyq(argv[3], argv[2]))) << '\n';
        return 0;
    }
    if ((command == "render" || command == "check") && argc == 6) {
        const auto report = instantiate(open_tyq(argv[3], argv[2]), size64(argv[4]));
        if (command == "render") {
            g::save(argv[5], report.ttf.data(), report.ttf.size());
        } else {
            const auto file = g::read_bytes(argv[5], g::max_font_bytes);
            check(std::string_view(reinterpret_cast<const char *>(report.ttf.data()), report.ttf.size()) == file,
                  "This TTF does not match the signed program at the requested size");
        }
        std::cout << j::serialize(report.fields) << '\n';
        return 0;
    }
    usage();
    return 1;
} catch (const std::exception &error) {
    std::cerr << "glyphometry-tyq: " << error.what() << '\n';
    return 1;
}
