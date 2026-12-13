#include "approval_cli.hpp"
#include "bridge.hpp"
#include "crypto.hpp"
#include "input.hpp"
#include "output.hpp"
#include "password.hpp"
#include "trust.hpp"
#include <charconv>
#include <iostream>

namespace glyphometry::tyq {
namespace {
using mcp::bytes_of;
using mcp::check;
namespace a = glyphometry::approval;

std::uint64_t expiry(std::string_view s) {
    std::uint64_t result{};
    const auto end = s.data() + s.size();
    const auto parse = std::from_chars(s.data(), end, result);
    check(parse.ec == std::errc{} && parse.ptr == end && result && s.front() != '0',
          "Expected a positive expiry in Unix seconds");
    return result;
}

void publish_list(int argc, char **argv, bool pipe) {
    a::Batch batch(parse_address(argv[3]));
    std::string_view previous;
    std::uint64_t expires = 0;
    bool added = false, empty = false;
    for (int i = 5; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (option == "--previous" && previous.empty() && i+1 < argc && *argv[i+1]) {
            previous = argv[++i];
        } else if (option == "--expires" && !expires && i+1 < argc) {
            expires = expiry(argv[++i]);
        } else if (option == "--empty" && !empty) {
            empty = true;
        } else if ((option == "--font" && i+1 < argc) || (option == "--detached" && i+2 < argc)) {
            const auto data = read_bytes(argv[++i], max_font_bytes);
            const auto record = option == "--detached" ? read_bytes(argv[++i], ownership::record_size) : std::string{};
            batch.add(bytes_of(data), bytes_of(record));
            added = true;
        } else {
            throw std::invalid_argument("Unknown, incomplete or duplicate approval option");
        }
    }
    check(added != empty && (!empty || !previous.empty()), "Supply copies or explicitly withdraw all with --previous and --empty");
    const auto result = [&] {
        const auto encrypted = read_bytes(argv[2], key_record_size);
        const SigningKey key(encrypted, Password{}.read(pipe, false, KeyRole::authority), SigningRole::authority);
        return batch.publish(key.public_key(), [&](auto message) { return key.sign(message); }, checkpoint(previous), expires);
    }();
    save(argv[4], result.list.data(), result.list.size());
    std::cout << result.checkpoint << '\n';
}
} // namespace

bool approval_command(int argc, char **argv, bool pipe) {
    const std::string_view op(argv[1]);
    if (op == "authority-keygen" && argc == 3) {
        const auto key = generate_authority(Password{}.read(pipe, true, KeyRole::authority));
        save(argv[2], key.encrypted.data(), key.encrypted.size());
        std::cout << a::authority_address(key.public_key) << '\n';
    } else if (op == "authority-public" && argc == 3) {
        const auto encrypted = read_bytes(argv[2], key_record_size);
        const SigningKey key(encrypted, Password{}.read(pipe, false, KeyRole::authority), SigningRole::authority);
        std::cout << a::authority_address(key.public_key()) << '\n';
    } else if (op == "approve" && argc >= 6) {
        publish_list(argc, argv, pipe);
    } else if (!pipe && op == "start-approval" && (argc == 5 || argc == 6)) {
        const auto list = read_bytes(argv[4], a::max_list_bytes);
        const auto genesis = a::start(bytes_of(list), parse_address(argv[2]), a::parse_authority(argv[3]));
        if (argc == 6) {
            namespace fs = std::filesystem;
            const fs::path dir(argv[5]);
            check(fs::create_directory(dir), "Choose a new private approval store");
#ifndef _WIN32
            fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace);
#endif
            save(dir / "root.gmac", genesis.data(), genesis.size());
        }
        std::cout << genesis << '\n';
    } else if (!pipe && op == "update-approval" && argc == 4) {
        const std::filesystem::path dir(argv[2]);
        const auto state = read_history(dir);
        check(state.generation < 65536, "Approval store full");
        const auto list = read_bytes(argv[3], a::max_list_bytes);
        const auto next = a::advance(bytes_of(list), state.checkpoint);
        save(dir / (std::to_string(state.generation + 1) + ".gmah"), list.data(), a::header_size);
        std::cout << next << '\n';
    } else if (!pipe && op == "approval-head" && argc == 3) {
        std::cout << read_history(argv[2]).checkpoint << '\n';
    } else if (!pipe && op == "advance-approval" && argc == 4) {
        const auto list = read_bytes(argv[3], a::max_list_bytes);
        std::cout << a::advance(bytes_of(list), checkpoint(argv[2])) << '\n';
    } else if (!pipe && op == "prove" && (argc == 6 || argc == 7)) {
        const auto list = read_bytes(argv[3], a::max_list_bytes);
        const auto font = read_bytes(argv[5], max_font_bytes);
        const auto record = argc == 7 ? read_bytes(argv[6], ownership::record_size) : std::string{};
        const auto current = checkpoint(argv[2]);
        const auto result = a::prove(bytes_of(list), current, bytes_of(font), bytes_of(record));
        const auto permit = a::Permit::open(current, result.ticket, result.proof, validity(argv[2]));
        check_current(argv[2], current);
        permit.check_time();
        save(argv[4], result.proof.data(), result.proof.size());
        std::cout << result.ticket << '\n';
    } else if (!pipe && op == "approved" && (argc == 6 || argc == 7)) {
        const auto proof = read_bytes(argv[4], a::max_proof_bytes);
        const auto current = checkpoint(argv[2]);
        const auto permit = a::Permit::open(current, argv[3], bytes_of(proof), validity(argv[2]));
        const auto font = read_bytes(argv[5], max_font_bytes);
        const auto record = argc == 7 ? read_bytes(argv[6], ownership::record_size) : std::string{};
        const auto report = mcp::verify_approved(bytes_of(font), permit, bytes_of(record));
        check_current(argv[2], current);
        permit.check_time();
        std::cout << mcp::j::serialize(report) << '\n';
    } else {
        return false;
    }
    return true;
}
} // namespace glyphometry::tyq
