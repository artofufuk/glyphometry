#include <glyphometry/font.hpp>
#include <glyphometry/motion_evidence.hpp>
#include <boost/json.hpp>
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;
namespace j = boost::json;
namespace v = glyphometry::verification;

Contour square(const Rational& x, const Rational& y) {
    const Point a{x,y}, b{x+1,y}, c{x+1,y+1}, d{x,y+1};
    return {{a,b},{b,c},{c,d},{d,a}};
}

j::object model(std::string_view cost, j::array assignment, j::array rows,
                j::array columns, j::array edges) {
    return {{"model","directed-control-cycles/1"}, {"objective","sum-squared-translation/1"},
            {"cost",std::string(cost)}, {"assignment",std::move(assignment)},
            {"row_dual",std::move(rows)}, {"column_dual",std::move(columns)},
            {"optimal_edges",std::move(edges)}};
}

void full_wire(bool expected, const std::string& inputs, const std::string& proof,
               std::string_view label, const v::VerifyLimits& limits = {}) {
    const auto verdict = v::verify_serialized(inputs, proof, limits);
    if (expected != verdict.accepted)
        throw std::runtime_error(std::string(label) + ": " + verdict.reason);
}

void replay(bool expected, const v::Inputs& in, const j::object& proof,
            std::string_view label, const v::VerifyLimits& limits = {}) {
    full_wire(expected, v::encode_inputs(in),
              v::wrap_evidence(in,"contour-motion-v1",j::serialize(proof)), label, limits);
}

void ties() {
    v::Inputs in;
    in.left.raw.contours = {square(0,0), square(2,0)};
    in.right.raw.contours = {square(1,-1), square(1,1)};
    auto& rotated = in.right.raw.contours[1];
    std::rotate(rotated.begin(), rotated.begin() + 1, rotated.end());
    const auto good = model("4", {0,1}, {"2","2"}, {"0","0"},
                            {{0,0,"1","-1"},{0,1,"1","1"},
                             {1,0,"-1","-1"},{1,1,"-1","1"}});
    replay(true,in,good,"four equal-cost edges across two assignments");
    auto other = good;
    other["assignment"] = j::array{1,0};
    other["row_dual"] = j::array{"7/2","7/2"};
    other["column_dual"] = j::array{"-3/2","-3/2"};
    replay(true,in,other,"alternate optimum and rational gauge shift");
    auto reject = [&](auto edit, std::string_view label) {
        auto forged = good;
        edit(forged);
        replay(false,in,forged,label);
    };
    reject([](auto& p){p.at("optimal_edges").as_array().pop_back();}, "omit alternate optimal edge");
    reject([](auto& p){p.at("optimal_edges").at(2) = p.at("optimal_edges").at(1);}, "duplicate edge");
    reject([](auto& p){std::swap(p.at("optimal_edges").at(1),p.at("optimal_edges").at(2));},
           "permuted wire edge order");
    reject([](auto& p){p.at("optimal_edges").at(0).at(2) = "-1";}, "wrong signed translation");
    reject([](auto& p){p.at("optimal_edges").at(0).at(3) = "0";}, "wrong ordinate");
    reject([](auto& p){p.at("assignment").at(0) = 1;}, "nonbijective assignment");
    reject([](auto& p){p.at("assignment").at(1) = 2;}, "index outside outline");
    reject([](auto& p){p.at("cost") = "2";}, "false cost");
    reject([](auto& p){p.at("cost") = 4;}, "non-string rational cost");
    reject([](auto& p){p.at("row_dual").at(0) = "3"; p.at("column_dual").at(0) = "-1";},
           "feasible looking matched dual violates off-assignment edge");
    reject([](auto& p){p.at("row_dual").at(0) = "1";}, "dual slack on assigned edge");
    reject([](auto& p){p.at("row_dual").at(0) = "1/0";}, "denominator zero");
    reject([](auto& p){p.at("row_dual").at(0) = std::string(20000,'9');}, "oversized derived rational");
    reject([](auto& p){p.at("model") = "reverse-directions/1";}, "unknown shape equivalence");
    reject([](auto& p){p.at("objective") = "minimax/1";}, "different objective");
    reject([](auto& p){p.emplace("unproven_identity",true);}, "unrecognized field");

    v::VerifyLimits limits;
    limits.winding_visits = 1;
    replay(false,in,good,"incomplete eligibility graph under work limit",limits);
    limits = {};
    std::stop_source stopped;
    stopped.request_stop();
    limits.cancel = stopped.get_token();
    replay(false,in,good,"cancelled",limits);

    const auto wire = v::wrap_evidence(in,"contour-motion-v1",j::serialize(good));
    auto raw = j::parse(v::encode_inputs(in));
    raw.at("left").at("contours").at(0) = raw.at("left").at("contours").at(1);
    full_wire(false,j::serialize(raw),wire,"geometry changed under old hash");

    auto changed = in;
    changed.left.transform[4] = 10;
    changed.right.transform[4] = 10;
    replay(false,changed,good,"common nonidentity transform despite preserved displacements");
    changed = in;
    changed.left.raw.units_per_em = 2000;
    for (auto& c : changed.left.raw.contours)
        for (auto& s : c)
            for (auto& p : s) { p.x *= 2; p.y *= 2; }
    replay(false,changed,good,"different raw UPM giving identical prepared coordinates");
    changed = in;
    std::reverse(changed.right.raw.contours[0].begin(),changed.right.raw.contours[0].end());
    for (auto& s : changed.right.raw.contours[0]) std::reverse(s.begin(),s.end());
    replay(false,changed,good,"rebound winding reversal");
    changed = in;
    auto& c = changed.right.raw.contours[0];
    c.front().insert(c.front().begin()+1, Point{Rational(3)/2,-1});
    replay(false,changed,good,"collinear control changes exact degree");
}

void tight_but_excluded() {
    v::Inputs in;
    in.left.raw.contours = {square(0,0), square(1,0)};
    in.right.raw = in.left.raw;
    // Dual(0,1) is tight, but its reverse alternating path has positive slack.
    auto good = model("0",{0,1},{"1","0"},{"-1","0"},{{0,0,"0","0"},{1,1,"0","0"}});
    replay(true,in,good,"tight edge excluded from all optima");
    good.at("optimal_edges") = j::array{{0,0,"0","0"},{0,1,"1","0"},{1,1,"0","0"}};
    replay(false,in,good,"spurious tight edge without alternating cycle");

    // A cost-2 assignment of the same two squares is geometrically possible.
    // Its matched constraints can be made tight only at the cost of violating
    // at least one unassigned eligible edge.
    const auto false_optimum = model("2",{1,0},{"1","1"},{"0","0"},
                                     {{0,1,"1","0"},{1,0,"-1","0"}});
    replay(false,in,false_optimum,"feasible but suboptimal correspondence");
}

void historical(const std::filesystem::path& fixtures) {
    Font old(fixtures / "DejaVuSans-2.35.ttf"), current(fixtures / "DejaVuSans-2.36.ttf");
    v::Inputs in;
    in.left.raw = old.outline(6199);
    in.left.source_sha256 = old.sha256();
    in.left.glyph = "6199";
    in.right.raw = current.outline(6211);
    in.right.source_sha256 = current.sha256();
    in.right.glyph = "6211";
    in.comparison_upm = 2048;
    if (old.sha256() != "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22" ||
        current.sha256() != "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2d")
        throw std::runtime_error("unexpected historical inputs");

    // Across the three physical square outlines, the centroid-column dot can
    // swap with either flank. The separately recorded indexed motion is more costly.
    const auto reference = model("4886250", {0,2,1,3},
                                 {"0","1838125","1210000","1210000"}, {"0","628125","0","0"},
                                 {{0,0,"0","0"},{1,2,"125","-1350"},{1,3,"-125","-1350"},
                                  {2,1,"-125","-1350"},{2,2,"0","-1100"},
                                  {3,1,"125","-1350"},{3,3,"0","-1100"}});
    replay(true,in,reference,"hand-calculated three-dot Arabic dual and optimal edge union");
    auto forged = reference;
    forged.at("assignment") = j::array{0,1,2,3};
    forged.at("cost") = "4980000";
    replay(false,in,forged,"indexed source assignment substituted for minimum");
    const auto result = minimum_contour_motion(in.left.raw,in.right.raw);
    if (result.status != MotionStatus::certified)
        throw std::runtime_error("producer did not resolve historical pair");
    const auto generated = v::encode_motion(in,result);
    full_wire(true,v::encode_inputs(in),generated,"real producer wire");
    const auto actual = j::parse(generated).at("proof").as_object();
    if (actual.at("cost") != reference.at("cost") || actual.at("optimal_edges") != reference.at("optimal_edges"))
        throw std::runtime_error("historical prediction disagrees with hand calculation");
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::invalid_argument("expected historical fixture directory");
        const v::Inputs empty;
        replay(true,empty,model("0",{},{},{},{}),"empty assignment");
        ties();
        tight_but_excluded();
        historical(argv[1]);
        std::cout << "Verified hand-derived ties, dual certificates and historical DejaVu motion.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
