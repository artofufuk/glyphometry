#include <glyphometry/tts.hpp>
#include <glyphometry/ownership.hpp>
#include "address.hpp"
#include "crypto.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::tts;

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
    throw std::runtime_error("Unexpected acceptance");
}

FontDesign design(unsigned width) {
    FontDesign result;
    result.options.family = "Parcel";
    result.options.postscript_name = "Parcel-Regular";
    Outline bar;
    bar.units_per_em = 1000;
    const Point a{50,0}, b{50,600}, c{250,600}, d{250,0};
    bar.contours.push_back({{a,b}, {b,c}, {c,d}, {d,a}});
    result.letters = {{65,width,bar}, {86,300,bar}};
    return result;
}

void test() {
    constexpr auto pass = "disposable test passphrase";
    const auto local = tyq::generate_key(pass);
    const tyq::SigningKey author(local.encrypted, pass);
    const auto alice = generate_recipient(pass), bob = generate_recipient(pass);
    expect(alice.address != bob.address && alice.address.starts_with("ttsr1") &&
           alice.encrypted.size() == 84 && alice.encrypted.starts_with("TTSKEY"), "Recipient identity");
    const RecipientKey owner(alice.encrypted, pass), other_owner(bob.encrypted, pass);
    expect(owner.address() == alice.address, "Address recovery");
    rejects([&] { (void)RecipientKey(local.encrypted, pass); });
    rejects([&] { (void)tyq::SigningKey(alice.encrypted, pass); });
    rejects([&] { (void)tyq::parse_address(alice.address); });
    const auto source = compile_design(design(300)).bytes;
    unsigned calls = 0;
    const auto sign = [&](View message) {
        ++calls;
        return author.sign(message);
    };
    const auto send = [&](View bytes, std::string_view recipient) {
        return seal(bytes, recipient, local.public_key, sign);
    };
    rejects([&] { (void)send({}, alice.address); });
    rejects([&] { (void)send(source, tyq::address(local.public_key)); });
    auto typo = alice.address;
    typo.back() = typo.back() == 'a' ? 'b' : 'a';
    rejects([&] { (void)send(source, typo); });
    tyq::PublicKey invalid{};
    rejects([&] { (void)send(source, tyq::encode_address("ttsr", invalid)); });
    invalid[0] = 1;
    rejects([&] { (void)send(source, tyq::encode_address("ttsr", invalid)); });
    auto alternate = tyq::decode_address("ttsr", alice.address);
    alternate.back() |= 0x80;
    rejects([&] { (void)send(source, tyq::encode_address("ttsr", alternate)); });
    rejects([&] { (void)seal(source, alice.address, local.public_key, {}); });
    expect(!calls, "Invalid request reached publisher");

    const auto a = send(source, alice.address);
    const auto again = send(source, alice.address);
    const auto b = send(source, bob.address);
    const auto revision = send(compile_design(design(301)).bytes, alice.address);
    expect(calls == 4 && a.bytes.size() == source.size() + 160, "Unexpected wire size or signature count");
    expect(a.receipt.font_sha256 == detail::sha256(source) && a.receipt.delivery_sha256 == detail::sha256(a.bytes),
           "Incorrect receipt digests");
    expect(a.receipt.font_sha256 == again.receipt.font_sha256 && a.receipt.font_sha256 == b.receipt.font_sha256 &&
           a.receipt.font_sha256 != revision.receipt.font_sha256, "Font identity");
    expect(a.bytes != again.bytes && a.bytes != b.bytes &&
           !std::equal(a.bytes.begin() + 48, a.bytes.begin() + 80, again.bytes.begin() + 48),
           "Missing fresh encapsulation");
    const auto receipt = Receipt::parse(a.receipt.text());
    expect(receipt.text() == a.receipt.text(), "Receipt encoding");
    for (std::size_t i = 0; i < receipt.text().size(); ++i) {
        auto malformed = receipt.text();
        malformed[i] = 'Z';
        rejects([&] { (void)Receipt::parse(malformed); });
    }
    rejects([&] { (void)Receipt::parse(receipt.text() + " "); });
    rejects([&] { (void)Receipt::parse(tyq::address(local.public_key)); });
    const auto checked = VerifiedDelivery::verify(a.bytes, local.public_key, receipt);
    expect(checked.open(owner) == source, "Recipient round trip");
    rejects([&] { (void)checked.open(other_owner); });
    rejects([&] { (void)RecipientKey(alice.encrypted, "incorrect passphrase"); });
    rejects([&] { (void)VerifiedDelivery::verify(again.bytes, local.public_key, receipt); });
    rejects([&] { (void)VerifiedDelivery::verify(revision.bytes, local.public_key, receipt); });
    auto other = receipt;
    other.font_sha256 = revision.receipt.font_sha256;
    rejects([&] { (void)VerifiedDelivery::verify(a.bytes, local.public_key, other); });
    const auto second = tyq::generate_key(pass);
    const tyq::SigningKey guest(second.encrypted, pass);
    const auto guest_sign = [&](View message) { return guest.sign(message); };
    const auto stamp_sign = [&](View message) { return author.sign(message); };
    const auto proof = ownership::issue(source, "İz Atölye", local.public_key, stamp_sign);
    const auto stamped = ownership::embed(source, proof, local.public_key);
    const auto delivery = seal(stamped, alice.address, local.public_key, stamp_sign);
    const auto opened = VerifiedDelivery::verify(delivery.bytes, local.public_key, delivery.receipt).open(owner);
    expect(opened == stamped && ownership::verify_embedded(opened, local.public_key).owner == "İz Atölye",
           "Ownership claim lost in delivery");
    rejects([&] { (void)seal(stamped, alice.address, second.public_key, guest_sign); });
    const auto foreign = seal(source, alice.address, second.public_key, guest_sign);
    rejects([&] { (void)VerifiedDelivery::verify(foreign.bytes, local.public_key, foreign.receipt); });
    rejects([&] { (void)seal(source, alice.address, local.public_key, guest_sign); });
    expect(checked.publisher() == local.public_key, "Publisher binding");

    // A genuine signature must never stand in for the recipient's AEAD check.
    auto damaged = a;
    damaged.bytes[80] ^= 1;
    std::copy(receipt.font_sha256.begin(), receipt.font_sha256.end(), damaged.bytes.end() - 64);
    const auto signature = author.sign(damaged.bytes);
    std::copy(signature.begin(), signature.end(), damaged.bytes.end() - 64);
    damaged.receipt.delivery_sha256 = detail::sha256(damaged.bytes);
    const auto damaged_signed = VerifiedDelivery::verify(damaged.bytes, local.public_key, damaged.receipt);
    rejects([&] { (void)damaged_signed.open(owner); });
    auto transient = a.bytes;
    const auto snapshot = VerifiedDelivery::verify(transient, local.public_key, receipt);
    std::fill(transient.begin(), transient.end(), 0);
    expect(snapshot.open(owner) == source, "Verification retained mutable input");

    // Test signed framing, including the outer signature independently of the file hash.
    auto changed = a.bytes;
    for (std::size_t at = 0; at < a.bytes.size(); ++at) {
        changed[at] ^= 1;
        auto pin = receipt;
        pin.delivery_sha256 = detail::sha256(changed);
        rejects([&] { (void)VerifiedDelivery::verify(changed, local.public_key, pin); });
        changed[at] ^= 1;
    }
    for (std::size_t i = 0; i < a.bytes.size(); ++i)
        rejects([&] { (void)VerifiedDelivery::verify(View(a.bytes).first(i), local.public_key, receipt); });
    changed.push_back(0);
    rejects([&] { (void)VerifiedDelivery::verify(changed, local.public_key, receipt); });
    std::stop_source stopped;
    stopped.request_stop();
    rejects([&] { (void)checked.open(owner, stopped.get_token()); });
    rejects([&] { (void)seal(source, alice.address, local.public_key, sign, stopped.get_token()); });
    expect(calls == 4, "Cancelled request reached signer");
    std::stop_source in_flight;
    rejects([&] {
        (void)seal(source, alice.address, local.public_key, [&](View message) {
            in_flight.request_stop();
            return author.sign(message);
        }, in_flight.get_token());
    });

    const auto publication = tyq::publish(design(300), {12,96,{{65,86,30,{-10,-90,-90,-10}}}},
                                          local.public_key, sign);
    const auto wrapped = send(publication, alice.address);
    expect(VerifiedDelivery::verify(wrapped.bytes, local.public_key, wrapped.receipt).open(owner) == publication,
           "Signed TYQ round trip");
    auto wrong = local.public_key;
    wrong.back() ^= 1;
    const auto before = calls;
    rejects([&] { (void)seal(publication, alice.address, wrong, sign); });
    expect(calls == before, "Inconsistent inner signer reached outer callback");
}
} // namespace

int main() try {
    test();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
