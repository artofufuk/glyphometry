#include <glyphometry/tts.hpp>
#include "crypto.hpp"
#include "input.hpp"
#include "output.hpp"
#include "password.hpp"
#include <openssl/crypto.h>

#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
namespace t = glyphometry::tts;
namespace local = glyphometry::tyq;

// Keep the lifetime of the CLI's plaintext copies bounded on both success and failure.
template<class Buffer> struct Clear {
    Buffer &buffer;
    ~Clear() { OPENSSL_cleanse(buffer.data(), buffer.size()); }
};

t::View view(const std::string &data) {
    return {reinterpret_cast<const std::uint8_t *>(data.data()), data.size()};
}

void usage() {
    std::cout <<
        "glyphometry-tts keygen NEW.ttskey [--password-stdin]\n"
        "glyphometry-tts public KEY.ttskey [--password-stdin]\n"
        "glyphometry-tts seal SIGNER.tyqkey RECIPIENT FONT NEW.tts [--password-stdin]\n"
        "glyphometry-tts verify PUBLISHER RECEIPT FILE.tts\n"
        "glyphometry-tts open KEY.ttskey PUBLISHER RECEIPT FILE.tts NEW_FONT [--password-stdin]\n"
        "Authenticate the ttsr1 recipient and tyq1 publisher addresses independently.\n"
        "Pin the expected receipt (tts1@font-sha256@delivery-sha256) to select one delivery.\n";
}

void report(const t::VerifiedDelivery &delivery, bool opened) {
    const auto &receipt = delivery.receipt();
    // All strings here are fixed-length lowercase addresses or validated hex.
    std::cout << "{\"format\":\"tts/1\",\"publisher\":\"" << local::address(delivery.publisher())
              << "\",\"fontSha256\":\"" << receipt.font_sha256
              << "\",\"deliverySha256\":\"" << receipt.delivery_sha256
              << "\",\"signatureVerified\":true,\"plaintextVerified\":" << (opened ? "true" : "false") << "}\n";
}

t::VerifiedDelivery authenticate(const char *publisher, const char *receipt, const char *file) {
    const auto trusted = local::parse_address(publisher);
    const auto expected = t::Receipt::parse(receipt);
    const auto bytes = local::read_bytes(file, t::max_envelope_bytes);
    return t::VerifiedDelivery::verify(view(bytes), trusted, expected);
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 2 || std::string_view(argv[1]) == "--help") {
        usage();
        return argc < 2 ? 1 : 0;
    }
    const std::string_view command(argv[1]);
    const bool pipe = std::string_view(argv[argc - 1]) == "--password-stdin";
    if (pipe)
        --argc;
    if (command == "keygen" && argc == 3) {
        const auto key = t::generate_recipient(local::Password{}.read(pipe, true, local::KeyRole::recipient));
        local::save(argv[2], key.encrypted.data(), key.encrypted.size());
        std::cout << key.address << '\n';
    } else if (command == "public" && argc == 3) {
        const auto key = local::read_bytes(argv[2], local::key_record_size);
        const t::RecipientKey recipient(key, local::Password{}.read(pipe, false, local::KeyRole::recipient));
        std::cout << recipient.address() << '\n';
    } else if (command == "seal" && argc == 6) {
        const auto key = local::read_bytes(argv[2], local::key_record_size);
        auto source = local::read_bytes(argv[4], local::max_publication_bytes);
        Clear guard{source};
        const auto result = [&] {
            const local::SigningKey author(key, local::Password{}.read(pipe, false));
            return t::seal(view(source), argv[3], author.public_key(),
                           [&](t::View message) { return author.sign(message); });
        }();
        local::save(argv[5], result.bytes.data(), result.bytes.size());
        std::cout << result.receipt.text() << '\n';
    } else if (command == "verify" && argc == 5 && !pipe) {
        report(authenticate(argv[2], argv[3], argv[4]), false);
    } else if (command == "open" && argc == 7) {
        const auto delivery = authenticate(argv[3], argv[4], argv[5]);
        const auto key = local::read_bytes(argv[2], local::key_record_size);
        auto source = [&] {
            const t::RecipientKey recipient(key, local::Password{}.read(pipe, false, local::KeyRole::recipient));
            return delivery.open(recipient);
        }();
        Clear guard{source};
        local::save(argv[6], source.data(), source.size());
        report(delivery, true);
    } else {
        usage();
        return 1;
    }
    return 0;
} catch (const std::exception &error) {
    std::cerr << "glyphometry-tts: " << error.what() << '\n';
    return 1;
}
