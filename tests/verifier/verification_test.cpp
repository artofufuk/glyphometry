#include <glyphometry/verifier.hpp>
#include <glyphometry/representation.hpp>
#include <boost/json.hpp>
#include <iostream>
#include <stdexcept>

using namespace glyphometry;
using namespace glyphometry::verification;
namespace j = boost::json;
namespace {
void expect(bool condition, const char* label) {
    if (!condition) throw std::runtime_error(label);
}
Outline cap(int height) {
    Outline out;
    out.contours = {{{{0,0},{2,height},{4,0}},{{4,0},{0,0}}}};
    return out;
}
void run() {
    Inputs inputs{.left={.raw=cap(4)},.right={.raw=cap(4)},.mapping="analytic-cap"};
    inputs.right.raw.contours={{{{0,0},{1,2},{2,2}},{{2,2},{3,2},{4,0}},{{4,0},{0,0}}}};
    inputs.left.source_sha256 = std::string(64,'a');
    RepresentationProof proof{false,{{0,0,{
        {{0,0,Rational(1)/2},{0,0,1}},{{0,Rational(1)/2,1},{1,0,1}},{{1,0,1},{2,0,1}}
    }}}};
    const auto raw = encode_inputs(inputs), record = encode_representation(inputs,proof);
    expect(verify_serialized(raw,record).accepted, "valid exact split");
    auto reject = [&](auto mutate) {
        auto v = j::parse(record);
        mutate(v.as_object());
        expect(!verify_serialized(raw,j::serialize(v)).accepted,"accepted altered record");
    };
    reject([](auto& o){ o["schema"]="future"; });
    reject([](auto& o){ o["family"]="future"; });
    reject([](auto& o){ o["binding"].as_object()["fill"]="evenodd"; });
    reject([](auto& o){ o["binding"].as_object()["mapping"]="b"; });
    for (const char* name : {"source_sha256","effective_sha256","raw_sha256","glyph","frame","features","snapshot_method"}) {
        reject([&](auto& o){ o["binding"].as_object()["left"].as_object()[name]="wrong"; });
    }
    reject([](auto& o){ o["binding"].as_object()["comparison_upm"]=500; });
    reject([](auto& o){ o["binding"].as_object()["left"].as_object()["upm"]=2048; });
    reject([](auto& o){ o["binding"].as_object()["left"].as_object()["after_upm_affine"].as_array()[5]="9"; });
    auto pieces=[](auto& o)->j::array& {
        return o["proof"].as_object()["contours"].as_array().at(0).as_object().at("pieces").as_array();
    };
    reject([&](auto& o){ auto& p=pieces(o); p.erase(p.begin()); });
    reject([&](auto& o){ auto& p=pieces(o); auto duplicate=p.front(); p.emplace_back(duplicate); });
    reject([&](auto& o){ auto& p=pieces(o); p[0].as_array()[0].as_array()[2]="1/3"; });
    reject([](auto& o){ o["proof"].as_object()["reversed"]=true; });
    reject([](auto& o){ o["proof"].as_object()["contours"].as_array().clear(); });
    auto mid=inputs;
    mid.right.raw.contours[0][0][1].y+=1;
    expect(!verify_serialized(encode_inputs(mid),encode_representation(mid,proof)).accepted,"false polynomial identity");
    auto doubled=inputs;
    doubled.right.raw.units_per_em*=2;
    for (auto& s:doubled.right.raw.contours[0]) for (auto& p:s) { p.x*=2; p.y*=2; }
    expect(verify_serialized(encode_inputs(doubled),encode_representation(doubled,proof)).accepted,"exact UPM normalization");
    doubled.right.transform[4]=2;
    expect(!verify_serialized(encode_inputs(doubled),encode_representation(doubled,proof)).accepted,"ignored affine");
    expect(!verify_serialized(encode_inputs(doubled),record).accepted,"wrong external inputs");
    auto shape = inputs;
    shape.right.raw = cap(5);
    auto shapes = encode_inputs(shape);
    const Point p{2,Rational(9)/4};
    expect(verify_serialized(shapes,encode_difference(shape,p,{0,-1})).accepted,"interior witness");
    expect(!verify_serialized(shapes,encode_difference(shape,p,{0,-2})).accepted,"signed winding");
    expect(!verify_serialized(shapes,encode_difference(shape,{2,2},{0,-1})).accepted,"boundary point");
    expect(!verify_serialized(shapes,encode_difference(shape,{2,1},{-1,-1})).accepted,"equal nonzero memberships");
    auto hole=shape;
    auto reversed=hole.right.raw.contours[0];
    std::reverse(reversed.begin(),reversed.end());
    for(auto& s:reversed) std::reverse(s.begin(),s.end());
    hole.right.raw.contours.push_back(reversed);
    expect(verify_serialized(encode_inputs(hole),encode_difference(hole,{2,1},{-1,0})).accepted,"winding cancellation");
    auto bad_raw=j::parse(raw);
    bad_raw.as_object()["right"].as_object()["contours"].as_array()[0].as_array()[0].as_array()[1].as_array()[1]="9";
    expect(!verify_serialized(j::serialize(bad_raw),record).accepted,"tampered raw coordinates");
    auto duplicate="{\"schema\":\"ignored\","+record.substr(1);
    expect(!verify_serialized(raw,duplicate).accepted,"duplicate JSON field");
    VerifyLimits low;
    low.pieces=2;
    expect(!verify_serialized(raw,record,low).accepted,"piece budget");
    low={}; low.bytes_per_document=16;
    expect(!verify_serialized(raw,record,low).accepted,"byte budget");
    low={}; low.winding_visits=1;
    expect(!verify_serialized(shapes,encode_difference(shape,p,{0,-1}),low).accepted,"winding budget");
    low={}; low.input_bits=1;
    expect(!verify_serialized(raw,record,low).accepted,"coordinate bit limit");
    auto growth=inputs;
    const boost::multiprecision::cpp_int d=boost::multiprecision::cpp_int(1)<<180;
    growth.left.raw.contours[0][0][1]={Rational(1,d),Rational(1,d+2)};
    growth.left.transform[0]=Rational(1,d+1);
    growth.left.transform[1]=Rational(1,d+3);
    auto growth_verdict=verify_serialized(encode_inputs(growth),encode_representation(growth,proof));
    expect(!growth_verdict.accepted && growth_verdict.reason=="effective coordinate bit budget",
           "affine coordinate growth");
    std::stop_source cancel;
    cancel.request_stop();
    low={}; low.cancel=cancel.get_token();
    expect(!verify_serialized(raw,record,low).accepted,"cancel");
}
}
int main() {
    try { run(); std::cout<<"Verified exact split, interior witness, normalization, cancellation and rejection controls\n"; }
    catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
