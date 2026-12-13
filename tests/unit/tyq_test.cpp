#include <glyphometry/tyq.hpp>
#include <glyphometry/font.hpp>
#include <openssl/evp.h>
#include <algorithm>
#include <future>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::tyq;

void expect(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template<class F> void rejects(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("Expected rejection");
}

class Author {
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key_{EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"), EVP_PKEY_free};
public:
    PublicKey pub{};
    Author() {
        std::size_t n = pub.size();
        expect(key_ && EVP_PKEY_get_raw_public_key(key_.get(), pub.data(), &n) == 1 && n == pub.size(), "Keygen");
    }
    auto operator()(std::span<const std::uint8_t> message) const {
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        std::array<std::uint8_t, 64> signature{};
        std::size_t n = signature.size();
        expect(ctx && EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, key_.get()) == 1 &&
               EVP_DigestSign(ctx.get(), signature.data(), &n, message.data(), message.size()) == 1 &&
               n == signature.size(), "Sign");
        return signature;
    }
};

void test() {
    FontDesign design;
    design.options.family = "Band";
    design.options.postscript_name = "Band-Regular";
    Outline bar;
    bar.units_per_em = 1000;
    const Point a{50,0}, b{50,600}, c{250,600}, d{250,0};
    bar.contours.push_back({{a,b}, {b,c}, {c,d}, {d,a}});
    design.letters = {{86, 300, bar}, {65, 300, bar}};
    design.kerning = {{65,86,-10}};
    Program p{12,96,{{65,86,30,{-10,-90,-90,-10}}}};
    const Author author;
    const auto sign = [&](auto bytes) { return author(bytes); };
    const auto bytes = publish(design, p, author.pub, sign);
    expect(bytes == publish(design, p, author.pub, sign), "Nondeterministic publication");
    auto font = VerifiedFont::open(bytes, author.pub);
    expect(font.bounds()[0].least == -70 && font.bounds()[0].greatest == -10 &&
           font.bounds()[0].clearance_lower == 30, "Interior minimum or gap");
    expect(font.render(12*64).ttf == compile_design(design).bytes, "First endpoint");
    expect(font.render(96*64).ttf == font.render(12*64).ttf, "Last endpoint");
    auto middle = design;
    middle.kerning[0].adjustment = -70;
    expect(font.render(54*64).ttf == compile_design(middle).bytes, "Midpoint differs from a fresh compile");
    for (unsigned x = 12*64; x <= 96*64; ++x) {
        const auto at = font.render(x);
        expect(at.pairs[0].adjustment >= -70 && at.pairs[0].adjustment <= -10, "Envelope");
    }
    rejects([&] { (void)font.render(12*64-1); });
    rejects([&] { (void)font.render(96*64+1); });
    rejects([&] { (void)VerifiedFont::open(bytes, Author{}.pub); });
    rejects([&] { (void)VerifiedFont::open(bytes, author.pub, std::string(64, '0')); });
    const auto pinned = VerifiedFont::open(bytes, author.pub, font.sha256());
    expect(!font.release_pinned() && pinned.release_pinned() && pinned.sha256() == font.sha256(), "Digest pin");
    rejects([&] { (void)VerifiedFont::open(bytes, author.pub, std::string(64, 'A')); });
    rejects([&] { (void)VerifiedFont::open(bytes, author.pub, font.sha256().substr(1)); });
    rejects([&] { (void)publish(design, p, author.pub, [](auto) { return std::array<std::uint8_t, 64>{}; }); });

    const auto addr = address(author.pub);
    expect(addr.starts_with("tyq1") && parse_address(addr) == author.pub, "Publisher address");
    for (std::size_t i = 0; i < addr.size(); ++i) {
        auto typo = addr;
        typo[i] = typo[i] == 'q' ? 'p' : 'q';
        rejects([&] { (void)parse_address(typo); });
    }
    expect(font.parent_sha256().empty(), "Unexpected parent");
    const auto next = VerifiedFont::open(publish(design, p, author.pub, sign, &font), author.pub);
    const auto last = VerifiedFont::open(publish(design, p, author.pub, sign, &next), author.pub);
    expect(next.follows(font) && last.follows(next) && !last.follows(font) && !font.follows(next), "History");
    rejects([&] { (void)publish(design, p, Author{}.pub, sign, &font); });
    auto invalid = p;
    invalid.pairs.front().minimum_gap = 31;
    bool called = false;
    rejects([&] { (void)publish(design, invalid, author.pub, [&](auto data) { called = true; return sign(data); }); });
    expect(!called, "Invalid program reached signing callback");
    invalid = p;
    invalid.pairs.push_back(p.pairs[0]);
    rejects([&] { (void)publish(design, invalid, author.pub, sign); });
    invalid = p;
    invalid.pairs.front().controls.front() = 0;
    rejects([&] { (void)publish(design, invalid, author.pub, sign); });
    std::stop_source stopped;
    stopped.request_stop();
    rejects([&] { (void)VerifiedFont::open(bytes, author.pub, {}, stopped.get_token()); });

    std::stop_source during_signing;
    rejects([&] {
        (void)publish(design, p, author.pub, [&](auto data) {
            during_signing.request_stop();
            return sign(data);
        }, nullptr, during_signing.get_token());
    });
    expect(during_signing.stop_requested(), "Signing callback did not run");

    // Every selectable size clears 100 units, but the continuous minimum is 99.
    auto plain = design;
    plain.kerning.clear();
    Program narrow{12,13,{{65,86,100,{0,-149,32767,32767}}}};
    rejects([&] {
        (void)publish(plain, narrow, author.pub, [&](auto data) { called = true; return sign(data); });
    });
    expect(!called, "Off-grid minimum reached signer");
    narrow.pairs.front().minimum_gap = 99;
    const auto fine = VerifiedFont::open(publish(plain, narrow, author.pub, sign), author.pub);
    expect(fine.bounds()[0].least == -1 && fine.bounds()[0].clearance_lower == 99, "Off-grid minimum");
    for (unsigned x = 12*64; x <= 13*64; ++x)
        expect(fine.render(x).pairs[0].adjustment >= 0, "Unexpected grid minimum");

    // Exercise several PairSets, a shared left glyph and both halves of checksum words.
    Program group{1,4096,{{86,65,0,{0,21,-39,0}}, {65,86,0,{30,-80,30,-20}},
                          {65,65,0,{-10,0,33,1}}, {86,86,0,{3,0,-20,100}}}};
    const auto grouped = VerifiedFont::open(publish(plain, group, author.pub, sign), author.pub);
    const auto compare = [&](unsigned start) {
        auto fresh = plain;
        for (unsigned i = start; i <= 128; i += 2) {
            const auto instance = grouped.render(64 + (4096u - 1) * i / 2);
            fresh.kerning = instance.pairs;
            expect(instance.ttf == compile_design(fresh).bytes, "GPOS differs from a fresh compile");
        }
    };
    auto worker = std::async(std::launch::async, compare, 1);
    compare(0);
    worker.get();

    auto changed = bytes;
    for (auto &byte : changed) {
        byte ^= 1;
        rejects([&] { (void)VerifiedFont::open(changed, author.pub); });
        byte ^= 1;
    }
    for (std::size_t n = 0; n < bytes.size(); ++n)
        rejects([&] { (void)VerifiedFont::open(std::span(bytes).first(n), author.pub); });
    changed.push_back(0);
    rejects([&] { (void)VerifiedFont::open(changed, author.pub); });

    // An authenticated but malformed publication must still fail semantic validation.
    for (const unsigned at : {0, 9, 10, 15, 20, 23, 89, 91, 95, 99, 101, 108}) {
        changed = bytes;
        changed[at] ^= 1;
        const auto signature = sign(std::span(changed).first(changed.size() - 64));
        std::copy(signature.begin(), signature.end(), changed.end() - 64);
        rejects([&] { (void)VerifiedFont::open(changed, author.pub); });
    }
}
} // namespace

int main() try {
    test();
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
