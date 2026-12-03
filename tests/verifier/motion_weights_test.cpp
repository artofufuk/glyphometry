#include <glyphometry/font.hpp>
#include <glyphometry/motion_weights.hpp>
#include <boost/json.hpp>
#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace v = glyphometry::verification;
namespace j = boost::json;
using Permutation = std::vector<std::size_t>;
using Choices = std::set<Permutation>;

void require(bool ok, const char* label) {
    if (!ok) throw std::runtime_error(label);
}

Rational number(const j::value& field) {
    return Rational(std::string(field.as_string()));
}

Contour polygon(const std::vector<Point>& vertices) {
    Contour out;
    for (std::size_t i=0; i<vertices.size(); ++i)
        out.push_back({vertices[i],vertices[(i+1)%vertices.size()]});
    return out;
}

Contour square(int x, int y) {
    return polygon({{x,y},{x+1,y},{x+1,y+1},{x,y+1}});
}

Contour triangle(int x, int y) {
    return polygon({{x,y},{x+2,y},{x,y+1}});
}

j::object certified(const v::Inputs& in) {
    const std::string wire = contour_motion_weights_certificate(in);
    const auto verdict = v::verify_serialized(v::encode_inputs(in),wire);
    if (!verdict.accepted) throw std::runtime_error("honest weights certificate: " + verdict.reason);
    auto doc = j::parse(wire);
    require(doc.at("family") == "contour-motion-sensitivity-v1", "unexpected wire family");
    return doc.at("proof").as_object();
}

void must_reject(const v::Inputs& in, const j::object& proof, const char* label,
                 const v::VerifyLimits& limits = {}) {
    const auto bytes = v::wrap_evidence(in,"contour-motion-sensitivity-v1",j::serialize(proof));
    if (v::verify_serialized(v::encode_inputs(in),bytes,limits).accepted)
        throw std::runtime_error(label);
}

void outside_domain(const v::Inputs& in, const j::object& proof, const char* label) {
    bool declined = false;
    try { (void)contour_motion_weights_certificate(in); }
    catch (const MotionWeightsUnavailable&) { declined = true; }
    require(declined,label);
    must_reject(in,proof,label);
}

Choices active(const j::object& proof, const Rational& weight) {
    Choices out;
    for (const auto& row : proof.at("regimes").as_array()) {
        const auto& upper = row.at("through");
        if (weight < number(row.at("from")) || (!upper.is_null() && weight > number(upper))) continue;
        for (const auto& p : row.at("assignments").as_array()) {
            Permutation perm;
            for (const auto& i : p.as_array()) perm.push_back(i.to_number<std::size_t>());
            require(out.insert(perm).second,"duplicate active permutation");
        }
    }
    return out;
}

void six_way_crossing() {
    v::Inputs inputs;
    int power = 1;
    for (int i = 0; i < 6; ++i) {
        inputs.left.raw.contours.push_back(square(power, power));
        inputs.right.raw.contours.push_back(square(i, -i));
        power *= 8;
    }
    const auto proof = certified(inputs);
    const auto& rows = proof.at("regimes").as_array();
    std::size_t point_only = 0;
    for (const auto& row : rows)
        if (row.at("from") == "1" && row.at("through") == "1")
            ++point_only;
    require(rows.size() == 720 && point_only == 718, "lost point-optimal cost lines at six contours");
    require(active(proof, 1).size() == 720, "incomplete six-contour permutation set");
}

void regime(const j::object& proof, std::size_t index, const char* x2, const char* y2,
            const char* from, const char* through, std::size_t assignments) {
    const auto& row = proof.at("regimes").at(index);
    require(row.at("x2") == x2 && row.at("y2") == y2 && row.at("from") == from,
            "incorrect independently calculated costs or threshold");
    require(through ? row.at("through") == through : row.at("through").is_null(),
            "incorrect end of weight interval");
    require(row.at("assignments").as_array().size() == assignments,"wrong number of assignments in regime");
}

void triple_meeting() {
    v::Inputs in;
    for (int i=0; i<3; ++i) {
        in.left.raw.contours.push_back(square(i,i));
        in.right.raw.contours.push_back(square(i,-i));
    }
    for (int i : {9,12}) {
        in.left.raw.contours.push_back(triangle(i,i));
        in.right.raw.contours.push_back(triangle(i,i));
    }
    // The square costs satisfy H+V=20 for every bijection. Swapping the
    // independent triangle pair adds 18 to both axes, even at weight zero.
    const auto proof = certified(in);
    require(proof.at("admissible").to_number<unsigned>() == 12, "eligible but dominated assignments lost");
    require(proof.at("regimes").as_array().size() == 4, "four lines meet at one weight");
    regime(proof,0,"0","20","1",nullptr,1);
    regime(proof,1,"2","18","1","1",2);
    regime(proof,2,"6","14","1","1",2);
    regime(proof,3,"8","12","0","1",1);
    require(active(proof,0) == Choices{{2,1,0,3,4}}, "vertical-only assignment");
    require(active(proof,1).size() == 6, "two point-only cost groups must survive");
    require(active(proof,2) == Choices{{0,1,2,3,4}}, "horizontal-dominant assignment");

    auto tamper = [&](auto edit, const char* label) {
        auto forged = proof;
        edit(forged);
        must_reject(in,forged,label);
    };
    tamper([](auto& p){p.at("admissible") = 6;},"omitted dominated assignments");
    tamper([](auto& p){
        auto& rows = p.at("regimes").as_array(); rows.erase(rows.begin()+1);
    },"omitted point-only line");
    tamper([](auto& p){p.at("regimes").at(1).at("through") = "3/2";},"false interval endpoint");
    tamper([](auto& p){p.at("regimes").at(1).at("from") = "01";},"noncanonical interval");
    tamper([](auto& p){p.at("regimes").at(0).at("through") = "100";},"unbounded tail truncated");
    tamper([](auto& p){p.at("regimes").at(0).at("x2") = "1";},"wrong cost coefficient");
    tamper([](auto& p){p.at("regimes").at(1).at("assignments").as_array().pop_back();},"missing optimal permutation");
    tamper([](auto& p){auto& a = p.at("regimes").at(1).at("assignments").as_array(); std::swap(a[0],a[1]);},
           "noncanonical order within tied costs");
    tamper([](auto& p){p.at("regimes").at(2).at("assignments").at(0).at(0) = 99;},"out-of-range target");
    tamper([](auto& p){p.at("objective") = "x2-plus-lambda-y2/1";},"substituted objective");
    tamper([](auto& p){
        auto& rows=p.at("regimes").as_array();
        auto extra=rows.at(3);
        extra.at("x2")="26"; extra.at("y2")="30";
        rows.push_back(std::move(extra));
    },"dominated regime marked optimal");

    auto scaled = in;
    for (auto* o : {&scaled.left.raw,&scaled.right.raw}) {
        for (auto& c : o->contours) {
            std::rotate(c.begin(),c.begin()+1,c.end());
            for (auto& s : c) for (auto& pt : s) { pt.x = 2*pt.x+1; pt.y -= 3; }
        }
    }
    const auto scaled_proof = certified(scaled);
    require(active(scaled_proof,Rational(1)/4) == active(proof,1),"horizontal scale moves crossover by factor four");
    regime(scaled_proof,1,"8","18","1/4","1/4",2);

    v::VerifyLimits reduced;
    reduced.winding_visits = 1;
    must_reject(in,proof,"incomplete replay under work limit",reduced);
    reduced = {};
    reduced.pieces = 1;
    must_reject(in,proof,"incomplete permutation coverage",reduced);
}

void historical(const std::filesystem::path& dir) {
    const Font before(dir/"DejaVuSans-2.35.ttf"), after(dir/"DejaVuSans-2.36.ttf");
    v::Inputs in;
    in.left.raw = before.outline(6199);
    in.right.raw = after.outline(6211);
    in.left.source_sha256 = before.sha256();
    in.right.source_sha256 = after.sha256();
    in.left.glyph="6199"; in.right.glyph="6211";
    in.comparison_upm = 2048;
    const auto proof = certified(in);
    require(proof.at("admissible").to_number<unsigned>() == 6, "all three-dot bijections");
    require(proof.at("regimes").as_array().size() == 3,"three historical weight regimes");
    regime(proof,0,"0","4980000","4",nullptr,1);
    regime(proof,1,"31250","4855000","0","4",2);
    regime(proof,2,"93750","4855000","0","0",2);
    const Choices at_zero{{0,2,1,3},{0,2,3,1},{0,3,1,2},{0,3,2,1}};
    const Choices at_one{{0,2,1,3},{0,3,2,1}};
    const Choices at_four{{0,1,2,3},{0,2,1,3},{0,3,2,1}};
    require(active(proof,0) == at_zero, "only vertical displacement is penalized");
    require(active(proof,1) == at_one, "unit weight");
    require(active(proof,4) == at_four, "exact real crossover");
    require(active(proof,5) == Choices{{0,1,2,3}}, "indexed correspondence uniquely minimizes above crossover");
    auto forged = proof;
    forged.at("regimes").at(0).at("from") = "40001/10000";
    must_reject(in,forged,"rounded real threshold");

    // The historical lira has one contour and an independently measured
    // vertical translation of -5 font units. Its cost is independent of lambda.
    in.left.raw = before.outline(2959);
    in.right.raw = after.outline(2960);
    in.left.glyph = "2959";
    in.right.glyph = "2960";
    const auto lira = certified(in);
    require(lira.at("admissible").to_number<unsigned>() == 1, "single lira contour");
    regime(lira,0,"0","25","0",nullptr,1);
    require(active(lira,0) == Choices{{0}} && active(lira,100) == Choices{{0}},
            "lira response across all weights");
}

void limits_and_orientation() {
    v::Inputs simple;
    simple.left.raw.contours = {square(0,0)};
    simple.right.raw = simple.left.raw;
    const auto base = certified(simple);
    regime(base,0,"0","0","0",nullptr,1);
    const v::Inputs empty;
    const auto zero = certified(empty);
    require(active(zero,1) == Choices{Permutation{}}, "single empty permutation");

    auto reversed = simple;
    auto& c = reversed.right.raw.contours.front();
    std::reverse(c.begin(),c.end());
    for (auto& segment : c) std::reverse(segment.begin(),segment.end());
    outside_domain(reversed,base,"direction reversal");

    auto shifted_grid = [&](const Rational& amount) {
        auto shifted = simple;
        for (auto* o : {&shifted.left.raw,&shifted.right.raw})
            for (auto& segment : o->contours.front()) for (auto& p : segment) p.x += amount;
        return shifted;
    };
    (void)certified(shifted_grid(Rational(1)/65536));
    outside_domain(shifted_grid(Rational(1)/131072),base,"grid beyond 16 fractional bits");
    outside_domain(shifted_grid(Rational(1)/3),base,"non-dyadic control coordinate");
    outside_domain(shifted_grid(Rational(boost::multiprecision::cpp_int(1)<<40)),base,
                   "coordinate magnitude limit");
    auto too_many = simple;
    too_many.left.raw.contours.resize(7, square(0,0));
    too_many.right.raw = too_many.left.raw;
    outside_domain(too_many,base,"contour count limit");
    auto transformed = simple;
    transformed.left.transform[4] = 9;
    transformed.right.transform[4] = 9;
    outside_domain(transformed,base,"nonidentity selected frame");

    auto extreme = simple;
    const Rational coordinate = boost::multiprecision::cpp_int(1)<<40;
    for (auto& seg : extreme.left.raw.contours.front()) for (auto& p : seg) p.x -= coordinate;
    for (auto& seg : extreme.right.raw.contours.front()) for (auto& p : seg) p.x += coordinate-1;
    const auto far = certified(extreme);
    const Rational dx = 2*coordinate-1;
    require(number(far.at("regimes").at(0).at("x2")) == dx*dx,
            "squared translation exceeds 64-bit multiplication");
}

// Compare the reported winners with direct assignment scoring at every
// nonnegative pairwise crossing, within every intervening open interval,
// and in the final unbounded interval.
std::size_t exhaustive_sweep() {
    struct Candidate { Permutation p; Rational h, v; };
    std::size_t comparisons = 0;
    for (int trial=0; trial<12; ++trial) {
        const int n = 3 + trial%2;
        std::vector<Point> left, right;
        v::Inputs in;
        for (int i=0; i<n; ++i) {
            const int x = (i*(trial+1)+i*i)%7;
            const int y = (3*i+trial*i*i)%11;
            const int xx = (trial+2*i*i+3*i)%9;
            const int yy = (i*(trial+3)+2*i*i)%7;
            left.push_back({x,y}); right.push_back({xx,yy});
            in.left.raw.contours.push_back(square(x,y));
            in.right.raw.contours.push_back(square(xx,yy));
        }
        const auto profile = certified(in);
        Permutation order(n);
        std::iota(order.begin(),order.end(),0);
        std::vector<Candidate> candidates;
        do {
            Candidate c{order,0,0};
            for (int i=0; i<n; ++i) {
                const Rational dx=right[order[i]].x-left[i].x;
                const Rational dy=right[order[i]].y-left[i].y;
                c.h += dx*dx; c.v += dy*dy;
            }
            candidates.push_back(std::move(c));
        } while (std::next_permutation(order.begin(),order.end()));
        std::set<Rational> crossings{0};
        for (const auto& a:candidates) for (const auto& b:candidates) {
            if (a.h==b.h) continue;
            const Rational w=(b.v-a.v)/(a.h-b.h);
            if (w>=0) crossings.insert(w);
        }
        auto weights=crossings;
        for (auto i=std::next(crossings.begin()); i!=crossings.end(); ++i)
            weights.insert((*i+*std::prev(i))/2);
        weights.insert(*crossings.rbegin()+1);
        for (const auto& w:weights) {
            Choices expected;
            std::optional<Rational> best;
            for (const auto& c:candidates) {
                const Rational cost=w*c.h+c.v;
                if (!best || cost<*best) { best=cost; expected.clear(); }
                if (cost==*best) expected.insert(c.p);
            }
            require(active(profile,w)==expected,"direct scoring at a crossing or between crossings");
            ++comparisons;
        }
    }
    return comparisons;
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::invalid_argument("expected historical fixture directory");
        triple_meeting();
        six_way_crossing();
        historical(argv[1]);
        limits_and_orientation();
        std::cout << "Verified weighted contour optima, isolated ties, DejaVu crossover and input limits.\n"
                  << "Direct assignment comparisons across 12 controlled pairs: " << exhaustive_sweep() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
