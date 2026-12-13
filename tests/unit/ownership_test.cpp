#include <glyphometry/ownership.hpp>
#include <glyphometry/font.hpp>
#include "crypto.hpp"
#include "sha256.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::ownership;

void check(bool ok) {
    if (!ok)
        throw std::runtime_error("Unexpected claim result");
}

template<class F>
void reject(F f) {
    try { f(); }
    catch (const std::exception &) { return; }
    throw std::runtime_error("Unexpected acceptance");
}

tyq::Bytes load(const char *path) {
    std::ifstream file(path, std::ios::binary);
    tyq::Bytes data{std::istreambuf_iterator<char>(file), {}};
    check(!data.empty());
    return data;
}
} // namespace

int main(int argc, char **argv) try {
    check(argc == 4);
    const auto font = load(argv[1]), variable = load(argv[2]), signed_otf = load(argv[3]);
    const auto local = tyq::generate_key("test owner secret");
    const tyq::SigningKey signer(local.encrypted, "test owner secret");
    const auto key = signer.public_key();
    auto wrong = key;
    wrong[10] ^= 1;
    unsigned calls = 0;
    const auto sign = [&](View bytes) {
        ++calls;
        check(bytes.size() == 240);
        return signer.sign(bytes);
    };
    for (const auto *name : {"", " ", " leading", "trailing ", "tab\t", "\xc0\xaf", "\xE2\x80\xAE", "\xED\xA0\x80"})
        reject([&] { (void)issue(font, name, key, sign); });
    reject([&] { (void)issue(font, std::string(120,'x'), key, sign); });
    reject([&] { (void)issue({}, "Demo", key, sign); });
    check(!calls);
    const auto record = issue(font, "İz Atölye", key, sign);
    const auto other = issue(font, "İz Atölye", key, sign);
    const auto claim = verify(font, record, key);
    check(claim.copy_id.size() == 32 && claim.owner == "İz Atölye" && claim.source_sha256 == detail::sha256(font));
    check(claim.copy_id != verify(font, other, key).copy_id);
    const auto stamped = embed(font, record, key);
    check(stamped.size() == font.size() + 256 && verify_embedded(stamped, key).copy_id == claim.copy_id);
    check(Font(font).units_per_em() == Font(stamped).units_per_em());
    reject([&] { (void)issue(stamped, "Replacement", key, sign); });
    reject([&] { (void)issue(font, "Wrong", wrong, sign); });
    reject([&] { (void)verify_embedded(stamped, wrong); });
    reject([&] { (void)verify_embedded(font, key); });
    reject([&] { (void)verify(variable, record, key); });
    reject([&] { (void)verify(font, View(record).first(239), key); });
    auto changed = record;
    for (auto &b : changed) {
        b ^= 1;
        reject([&] { (void)verify(font, changed, key); });
        b ^= 1;
    }
    changed = stamped;
    for (auto &b : changed) {
        b ^= 1;
        reject([&] { (void)verify_embedded(changed, key); });
        b ^= 1;
    }
    // An intact whole-font sum does not authenticate even the final data words.
    const auto i = changed.size() - record_size;
    changed[i-4] ^= 128;
    changed[i-8] ^= 128;
    reject([&] { (void)verify_embedded(changed, key); });
    const auto var_record = issue(variable, std::string(119,'a'), key, sign);
    const auto marked = embed(variable, var_record, key);
    check(verify_embedded(marked, key).source_sha256 == detail::sha256(variable));
    check(Font(marked).is_variable());
    const auto otf_record = issue(signed_otf, "Example", key, sign);
    check(verify(signed_otf, otf_record, key).source_sha256 == detail::sha256(signed_otf));
    reject([&] { (void)embed(signed_otf, otf_record, key); });
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
