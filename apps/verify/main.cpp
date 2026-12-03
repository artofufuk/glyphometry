#include "clearance_change.hpp"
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

int report(boost::json::object result, int status) {
    std::cout << boost::json::serialize(result) << '\n';
    return std::cout ? status : 2;
}

int compare_clearances(int argc, char** argv) {
    if (argc != 6)
        return report({{"status", "error"}, {"reason", "expected before inputs and proof, then after inputs and proof"}}, 2);
    try {
        glyphometry::verification::VerifyLimits limits;
        std::array<glyphometry::verification::VerifiedClearance, 2> records;
        for (unsigned i = 0; i < records.size(); ++i) {
            auto inputs = read(argv[2 + 2 * i], limits.bytes_per_document);
            auto proof = read(argv[3 + 2 * i], limits.bytes_per_document);
            auto verdict = glyphometry::verification::verify_clearance_location(inputs, proof, limits);
            if (!verdict.measurement) {
                const auto packet = i == 0 ? "before" : "after";
                for (char& ch : verdict.reason)
                    if ('A' <= ch && ch <= 'Z') ch += 'a' - 'A';
                return report({{"status", "rejected"}, {"packet", packet}, {"reason", verdict.reason}}, 1);
            }
            records[i] = std::move(*verdict.measurement);
        }
        auto result = clearance_change::compare(records[0], records[1]);
        const int status = result.at("status") == "verified" ? 0 : 1;
        return report(std::move(result), status);
    } catch (const std::exception& ex) {
        return report({{"status", "error"}, {"reason", ex.what()}}, 2);
    }
}
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--clearance-change")
        return compare_clearances(argc, argv);
    if (argc != 3) {
        std::cerr << "Usage: glyphometry-verify INPUTS.json EVIDENCE.json\n"
                     "       glyphometry-verify --clearance-change before-inputs.json before-proof.json "
                     "after-inputs.json after-proof.json\n";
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
