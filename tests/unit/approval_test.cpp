#include <glyphometry/approval.hpp>
#include "crypto.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::approval;

void expect(bool value, const char *msg) {
    if (!value)
        throw std::runtime_error(msg);
}
template<class F> void reject(F f) {
    try { f(); }
    catch (const std::exception &) { return; }
    throw std::runtime_error("Expected rejection");
}

void test(View font) {
    constexpr std::string_view pass = "temporary approval test";
    const auto pub = tyq::generate_key(pass), auth = tyq::generate_authority(pass);
    const tyq::SigningKey a(pub.encrypted, pass), b(auth.encrypted, pass, tyq::SigningRole::authority);
    const auto p = a.public_key(), k = b.public_key();
    const auto sign = [&](View bytes) { return a.sign(bytes); };
    const auto approve = [&](View bytes) { return b.sign(bytes); };
    expect(parse_authority(authority_address(k)) == k, "Authority address");
    reject([&] { (void)tyq::parse_address(authority_address(k)); });
    reject([&] { (void)parse_authority(tyq::address(k)); });
    reject([&] { (void)tyq::SigningKey(auth.encrypted, pass); });
    reject([&] { (void)tyq::SigningKey(pub.encrypted, pass, tyq::SigningRole::authority); });
    reject([&] { (void)b.sign(font); });

    const auto record = ownership::issue(font, "İz Test", p, sign);
    const auto marked = ownership::embed(font, record, p);
    const auto other = ownership::issue(font, "İz Test", p, sign);
    const auto another = ownership::embed(font, other, p);
    Batch set(p);
    reject([&] { set.add(font); });
    reject([&] { set.add(font, View(record).first(230)); });
    reject([&] { Batch(k).add(marked); });
    set.add(marked);
    reject([&] { set.add(marked); });
    reject([&] { (void)set.publish(p, sign); });
    reject([&] { (void)set.publish(k, sign); });
    reject([&] { (void)set.publish(k, approve, {}, 1); });
    reject([&] { (void)set.publish(k, [&](View) { return tyq::Signature{}; }); });

    const auto first = set.publish(k, approve);
    expect(start(first.list,p,k) == first.checkpoint, "Initial checkpoint");
    reject([&] { (void)start(first.list,k,p); });
    reject([&] { (void)start(first.list,p,p); });
    const auto receipt = prove(first.list, first.checkpoint, marked);
    expect(receipt.proof.size() == header_size + 4, "Single copy proof size");
    const auto single = Permit::open(first.checkpoint, receipt.ticket, receipt.proof);
    reject([&] { (void)Permit::open(first.checkpoint, receipt.ticket, receipt.proof, Validity::require_expiry); });
    const auto limited = set.publish(k, approve, {}, 4102444800ull);
    const auto evidence = prove(limited.list, limited.checkpoint, marked);
    const auto timed = Permit::open(limited.checkpoint, receipt.ticket, evidence.proof, Validity::require_expiry);
    expect(timed.verify(marked).copy_id == single.verify(marked).copy_id, "Expiring permit");
    // Sign a valid historical edition without depending on a sleep or changing the host clock.
    auto expired = limited.list;
    std::fill(expired.begin()+80, expired.begin()+88, 0);
    expired[87] = 1;
    const auto past = approve(View(expired).first(header_size-64));
    std::copy(past.begin(), past.end(), expired.begin()+header_size-64);
    reject([&] { (void)start(expired, p, k); });
    const auto id = single.verify(marked).copy_id;
    expect(single.edition() == 1 && single.publisher() == p && single.authority() == k, "Permit roles");
    reject([&] { (void)single.verify(font); });
    reject([&] { (void)single.verify(font, record); });
    reject([&] { (void)single.verify(another); });
    reject([&] { (void)prove(first.list, first.checkpoint, another); });
    set.add(font, record);
    set.add(font, other);
    set.add(another);
    const auto third_record = ownership::issue(font, "İz Test", p, sign);
    set.add(font, third_record);
    const auto next = set.publish(k, approve, first.checkpoint);
    expect(approval::advance(next.list, first.checkpoint) == next.checkpoint, "Successor checkpoint");
    reject([&] { (void)start(next.list,p,k); });
    reject([&] { (void)approval::advance(first.list, next.checkpoint); });
    reject([&] { (void)approval::advance(next.list, next.checkpoint); });
    reject([&] { (void)Permit::open(next.checkpoint, receipt.ticket, receipt.proof); });
    const auto newer = prove(next.list, next.checkpoint, marked);
    const auto detached = prove(next.list, next.checkpoint, font, record);
    expect(newer.ticket == receipt.ticket && newer.ticket != detached.ticket, "Mode separation");
    const auto permit = Permit::open(next.checkpoint, newer.ticket, newer.proof);
    expect(permit.verify(marked).copy_id == id, "Copy identity across editions");
    const auto sidecar = Permit::open(next.checkpoint, detached.ticket, detached.proof);
    expect(sidecar.verify(font, record).copy_id == id, "Detached record");
    reject([&] { (void)sidecar.verify(font, other); });
    reject([&] { (void)sidecar.verify(marked); });
    reject([&] { (void)Permit::open(next.checkpoint, detached.ticket, newer.proof); });
    reject([&] { (void)permit.verify(another); });
    reject([&] { (void)permit.verify(marked, record); });
    const auto fork = Batch(p).publish(k, approve, first.checkpoint);
    const auto withdrawn = Batch(p).publish(k, approve, next.checkpoint);
    tyq::Bytes log(next.list.begin(), next.list.begin()+header_size);
    log.insert(log.end(), withdrawn.list.begin(), withdrawn.list.begin()+header_size);
    expect(replay(first.checkpoint, log) == withdrawn.checkpoint, "Journal head");
    for (const auto &minimum : {first.checkpoint, next.checkpoint, withdrawn.checkpoint})
        expect(replay(first.checkpoint, log, minimum) == withdrawn.checkpoint, "Known journal ancestor");
    reject([&] { (void)replay(first.checkpoint, log, fork.checkpoint); });
    reject([&] { (void)replay(first.checkpoint, {}, next.checkpoint); });
    reject([&] { (void)replay(first.checkpoint, View(log).first(header_size), withdrawn.checkpoint); });
    reject([&] { (void)replay(first.checkpoint, log, Batch(p).publish(k,approve).checkpoint); });
    reject([&] { (void)replay(next.checkpoint, {}); });
    reject([&] { (void)replay(first.checkpoint, View(log).last(header_size)); });
    log[100] ^= 1;
    reject([&] { (void)replay(first.checkpoint, log); });
    log.pop_back();
    reject([&] { (void)replay(first.checkpoint, log); });
    expect(approval::advance(withdrawn.list, next.checkpoint) == withdrawn.checkpoint, "Withdraw all");
    reject([&] { (void)approval::advance(withdrawn.list, first.checkpoint); });
    reject([&] { (void)approval::advance(withdrawn.list, fork.checkpoint); });
    reject([&] { (void)prove(withdrawn.list, withdrawn.checkpoint, marked); });
    reject([&] { (void)Permit::open(withdrawn.checkpoint, newer.ticket, newer.proof); });
    reject([&] { (void)Permit::open(fork.checkpoint, newer.ticket, newer.proof); });

    // Reject each changed byte, all strict prefixes and trailing data.
    auto proof = newer.proof;
    for (auto &c : proof) {
        c ^= 1;
        reject([&] { (void)Permit::open(next.checkpoint, newer.ticket, proof); });
        c ^= 1;
    }
    for (std::size_t n = 0; n < proof.size(); ++n)
        reject([&] { (void)Permit::open(next.checkpoint, newer.ticket, View(proof).first(n)); });
    proof.push_back(0);
    reject([&] { (void)Permit::open(next.checkpoint, newer.ticket, proof); });
    auto list = next.list;
    for (auto &c : list) {
        c ^= 1;
        reject([&] { (void)approval::advance(list, first.checkpoint); });
        c ^= 1;
    }
    auto cp = next.checkpoint;
    for (auto &c : cp) {
        c ^= 1;
        reject([&] { (void)Permit::open(cp, newer.ticket, newer.proof); });
        c ^= 1;
    }
    auto ticket = newer.ticket;
    for (auto &c : ticket) {
        c ^= 1;
        reject([&] { (void)Permit::open(next.checkpoint, ticket, newer.proof); });
        c ^= 1;
    }
    reject([&] { (void)Permit::open(cp + " ", ticket, newer.proof); });
    reject([&] { (void)Permit::open(cp, ticket + "\n", newer.proof); });

    // Compare every position of uneven trees and both sides of powers of two.
    std::vector<tyq::Bytes> records;
    Batch growing(p);
    for (unsigned n = 1; n <= 33; ++n) {
        records.push_back(ownership::issue(font, "Study", p, sign));
        growing.add(font, records.back());
        if (n > 9 && n != 15 && n != 16 && n != 17 && n != 31 && n != 32 && n != 33)
            continue;
        const auto pubset = growing.publish(k, approve);
        Batch reverse(p);
        for (auto it = records.rbegin(); it != records.rend(); ++it) {
            reverse.add(font, *it);
            const auto ev = prove(pubset.list, pubset.checkpoint, font, *it);
            const auto checked = Permit::open(pubset.checkpoint, ev.ticket, ev.proof);
            expect(checked.verify(font,*it).owner == "Study", "Merkle position");
        }
        expect(reverse.publish(k,approve).list == pubset.list, "Canonical set ordering");
    }
}
} // namespace

int main(int argc, char **argv) try {
    expect(argc == 2, "Expected font path");
    std::ifstream in(argv[1], std::ios::binary);
    tyq::Bytes data{std::istreambuf_iterator<char>(in), {}};
    test(data);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
