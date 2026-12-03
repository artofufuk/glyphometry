#include "verify_limits.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Missing seed input " + path.string());
    std::string data(std::istreambuf_iterator<char>{input}, {});
    while (!data.empty() && (data.back() == '\r' || data.back() == '\n')) data.pop_back();
    return data;
}
void packet(const fs::path& path, const std::string& selected, const std::string& proof) {
    auto result = glyphometry::verification::verify_serialized(selected, proof, smoke_verify_limits());
    if (!result.accepted) throw std::runtime_error("Invalid seed " + path.string() + " " + result.reason);
    if (selected.find('\n') != selected.npos || selected.size()+proof.size()+1 > 16384)
        throw std::runtime_error("Seed packet exceeds framing limit");
    std::ofstream file(path,std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file << selected << '\n' << proof;
    file.close();
}
int main(int argc, char** argv) try {
    if (argc != 3) throw std::runtime_error("Usage: fuzz_verifier_seed DIRECTORY EVIDENCE_DIR");
    namespace v = glyphometry::verification;
    const fs::path dir(argv[1]), evidence(argv[2]);
    fs::create_directories(dir);
    v::Inputs inputs;
    inputs.left.raw.contours = {{{{0,0},{4,0}},{{4,0},{4,4}},{{4,4},{0,4}},{{0,4},{0,0}}}};
    packet(dir/"inside-and-empty.packet", v::encode_inputs(inputs), v::encode_difference(inputs, {1,1}, {1,0}));
    const auto demo = evidence/"deep/representation";
    packet(dir/"representation.packet", read(demo/"inputs.json"), read(demo/"equal.json"));
    packet(dir/"area.packet", read(evidence/"measure/fused-cedilla.inputs.json"), read(evidence/"measure/fused-cedilla.proof.json"));
    const auto clearance = evidence/"deep/clearance";
    for (const std::string family : {"curve", "vertical"}) {
        packet(dir/(family + ".packet"), read(clearance/(family + "-inputs.json")),
               read(clearance/(family + "-proof.json")));
    }
    return 0;
} catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
