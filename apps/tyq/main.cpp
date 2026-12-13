#include "bridge.hpp"
#include "crypto.hpp"
#include <openssl/crypto.h>
#include <openssl/ui.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <iostream>
#if defined(_WIN32)
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {
using namespace glyphometry;
namespace g = glyphometry::tyq;
using namespace glyphometry::mcp;

struct Secret {
    std::array<char, 1026> buffer{};
    Secret() = default;
    Secret(const Secret &) = delete;
    Secret &operator=(const Secret &) = delete;
    ~Secret() { OPENSSL_cleanse(buffer.data(), buffer.size()); }

    std::string_view read(bool from_pipe, bool confirm) {
        std::size_t n = 0;
        if (from_pipe) {
#if defined(_WIN32)
            check(!_isatty(_fileno(stdin)), "Omit --password-stdin for a hidden interactive prompt");
#else
            check(!::isatty(STDIN_FILENO), "Omit --password-stdin for a hidden interactive prompt");
#endif
            std::cin.getline(buffer.data(), buffer.size());
            check(!std::cin.fail(), "Expected one password line on standard input");
            n = static_cast<std::size_t>(std::cin.gcount()) - (std::cin.eof() ? 0u : 1u);
        } else {
            check(UI_UTIL_read_pw_string(buffer.data(), static_cast<int>(buffer.size()),
                    "Local signing key password: ", confirm) == 0, "Password entry failed");
            n = std::char_traits<char>::length(buffer.data());
        }
        const std::string_view pass(buffer.data(), n);
        check(n >= 12 && n <= 1024 && pass.find('\0') == pass.npos, "Use a password of 12 to 1024 bytes");
        return pass;
    }
};

void save(const char *path, const void *bytes, std::size_t size) {
#if defined(_WIN32)
    auto *file = std::fopen(path, "wbx");
#else
    const int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    auto *file = fd < 0 ? nullptr : ::fdopen(fd, "wb");
    if (!file && fd >= 0)
        ::close(fd);
#endif
    check(file != nullptr, "Cannot create output. Use a new path in a private directory");
    const bool written = std::fwrite(bytes, 1, size, file) == size;
    const bool closed = std::fclose(file) == 0;
    check(written && closed, "Incomplete output. Discard the partial file");
}

j::object load_json(const char *path, std::size_t limit) {
    j::parse_options options{};
    options.max_depth = 32;
    const auto value = j::parse(read_bytes(path, limit), {}, options);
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
        "glyphometry-tyq publish KEY.tyqkey PROJECT.json PROGRAM.json NEW.tyq [--previous FILE.tyq] [--password-stdin]\n"
        "glyphometry-tyq verify TRUST FILE.tyq\n"
        "glyphometry-tyq chain TRUST ROOT.tyq NEXT.tyq [NEXT.tyq ...]\n"
        "glyphometry-tyq render TRUST FILE.tyq PPEM64 NEW.ttf\n"
        "glyphometry-tyq check TRUST FILE.tyq PPEM64 FILE.ttf\n"
        "TRUST is the lowercase tyq1 address optionally followed by @SHA256.\n";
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
    if (command == "keygen" && argc == 3) {
        Secret secret;
        const auto key = g::generate_key(secret.read(pipe, true));
        save(argv[2], key.encrypted.data(), key.encrypted.size());
        std::cout << g::address(key.public_key) << '\n';
        return 0;
    }
    if ((command == "public" && argc == 3) || (command == "publish" &&
        (argc == 6 || (argc == 8 && std::string_view(argv[6]) == "--previous")))) {
        const auto encrypted = read_bytes(argv[2], 4096);
        Secret secret;
        const auto pass = secret.read(pipe, false);
        const auto pub = g::public_key(encrypted, pass);
        if (command == "public") {
            std::cout << g::address(pub) << '\n';
            return 0;
        }
        const auto project = load_json(argv[3], 1024 * 1024);
        fields(project, {"name", "arguments"});
        check(string(project.at("name")) == "open_design", "Expected a saved studio project");
        const auto design = read_design(object(project.at("arguments")), true);
        validate_design(design, {});
        std::optional<g::VerifiedFont> previous;
        if (argc == 8)
            previous.emplace(open_tyq(argv[7], g::address(pub)));
        const auto bytes = g::publish(design, program(argv[4]), pub,
            [&](auto data) { return g::sign(encrypted, pass, data); }, previous ? &*previous : nullptr);
        const auto verified = g::VerifiedFont::open(bytes, pub);
        save(argv[5], bytes.data(), bytes.size());
        std::cout << j::serialize(describe(verified)) << '\n';
        return 0;
    }
    check(!pipe, "Only keygen, public and publish accept password input");
    if (command == "chain" && argc >= 5) {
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
        return 0;
    }
    if (command == "verify" && argc == 4) {
        std::cout << j::serialize(describe(open_tyq(argv[3], argv[2]))) << '\n';
        return 0;
    }
    if ((command == "render" || command == "check") && argc == 6) {
        const auto report = instantiate(open_tyq(argv[3], argv[2]), size64(argv[4]));
        if (command == "render") {
            save(argv[5], report.ttf.data(), report.ttf.size());
        } else {
            const auto file = read_bytes(argv[5], 16 * 1024 * 1024);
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
