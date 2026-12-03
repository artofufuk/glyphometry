#include <glyphometry/verifier.hpp>
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
std::string read(const char* path, std::size_t max) {
    std::ifstream file(path,std::ios::binary);
    if (!file) throw std::runtime_error("cannot open input file");
    std::string bytes;
    std::array<char,8192> data;
    while (file.read(data.data(),data.size()) || file.gcount()) {
        const auto n = static_cast<std::size_t>(file.gcount());
        if (n > max-bytes.size()) throw std::runtime_error("document byte budget");
        bytes.append(data.data(),n);
    }
    if (!file.eof()) throw std::runtime_error("cannot read input file");
    return bytes;
}
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: glyphometry-verify INPUTS.json EVIDENCE.json\n";
        return 2;
    }
    try {
        glyphometry::verification::VerifyLimits limits;
        auto inputs = read(argv[1],limits.bytes_per_document);
        auto evidence = read(argv[2],limits.bytes_per_document);
        auto verdict = glyphometry::verification::verify_serialized(inputs,evidence,limits);
        std::cout << (verdict.accepted?"verified ":"rejected ") << verdict.reason << '\n';
        return verdict.accepted?0:1;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 2;
    }
}
