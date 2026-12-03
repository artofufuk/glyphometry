#include <glyphometry/verifier.hpp>
#include <glyphometry/representation.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace glyphometry;
using namespace glyphometry::verification;
namespace fs = std::filesystem;
namespace {
Outline cap(int height) {
    Outline out;
    out.contours = {{{{0,0},{2,height},{4,0}},{{4,0},{0,0}}}};
    return out;
}
void write(const fs::path& file, const std::string& data) {
    std::ofstream out(file,std::ios::binary);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    out << data << '\n';
    out.close();
}
}
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: glyphometry-proof-demo NEW-DIRECTORY\n";
        return 2;
    }
    try {
        Inputs in{.left={.raw=cap(4)},.right={.raw=cap(4)},.mapping="analytic-quadratic-cap"};
        in.right.raw.contours={{{{0,0},{1,2},{2,2}},{{2,2},{3,2},{4,0}},{{4,0},{0,0}}}};
        auto result = compare_representation(in.left.raw,in.right.raw);
        if (!result.proof) throw std::runtime_error("producer did not supply a representation proof");
        auto equal = encode_representation(in,*result.proof);
        auto selected = encode_inputs(in);
        auto changed=in;
        changed.right.raw=cap(5);
        auto different=compare(changed.left.raw,changed.right.raw,{{2,Rational(9)/4}});
        if (different.decision != "different" || !different.witness || !different.winding)
            throw std::runtime_error("producer did not supply an interior witness");
        auto change=encode_difference(changed,*different.witness,*different.winding);
        auto changed_input=encode_inputs(changed);
        for (auto verdict : {verify_serialized(selected,equal),verify_serialized(changed_input,change)})
            if (!verdict.accepted) throw std::runtime_error(verdict.reason);
        fs::path directory(argv[1]);
        if (!fs::create_directory(directory)) throw std::runtime_error("output directory already exists");
        write(directory/"inputs.json",selected);
        write(directory/"equal.json",equal);
        write(directory/"perturbed-inputs.json",changed_input);
        write(directory/"different.json",change);
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
