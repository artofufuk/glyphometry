#include <glyphometry/font.hpp>
#include <glyphometry/motion_evidence.hpp>
#include <glyphometry/motion_weights.hpp>

#include <boost/json.hpp>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;
namespace fs = std::filesystem;
namespace j = boost::json;
namespace v = glyphometry::verification;

constexpr std::string_view usage =
    "Usage: glyphometry-motion BEFORE.ttf AFTER.ttf BEFORE_GID AFTER_GID NEW_OUTDIR [--weights]\n"
    "GIDs are decimal. The parent of NEW_OUTDIR must already exist.\n"
    "--weights also finds optimal assignments for the sum of lambda*dx^2 + dy^2 at every lambda >= 0.\n";

GlyphId parse_gid(std::string_view value) {
    GlyphId gid{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), gid);
    if (error != std::errc{} || end != value.data() + value.size())
        throw std::invalid_argument("Expected a decimal glyph ID in [0, 65535]");
    return gid;
}

v::Selection read_selection(const fs::path& file, GlyphId gid) {
    const Font font(file);
    if (gid >= font.glyph_count())
        throw std::out_of_range("GID " + std::to_string(gid) + " is outside " + file.string());
    const auto selected = font.sourced_outline(gid);
    v::Selection side;
    side.raw = selected.outline;
    side.source_sha256 = selected.source.sha256;
    side.glyph = std::to_string(selected.source.gid);
    side.snapshot_method = "static-font-explicit-gid";
    return side;
}

void write_file(const fs::path& path, std::string_view content) {
    std::ofstream stream;
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    stream.open(path, std::ios::binary);
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    stream.put('\n');
    stream.close();
}

void save(const fs::path& out, const std::string& inputs, const std::string& report,
          const std::string& proof, const std::string& weights) {
    // Directory creation reserves the destination for exactly one writer.
    // Readers use result.json, published last, as the completion marker.
    if (!fs::create_directory(out))
        throw std::runtime_error("Output directory already exists: " + out.string());
    try {
        write_file(out / "inputs.json", inputs);
        if (!proof.empty())
            write_file(out / "proof.json", proof);
        if (!weights.empty())
            write_file(out / "weights.json", weights);
        write_file(out / "result.pending", report);
        fs::rename(out / "result.pending", out / "result.json");
    } catch (...) {
        std::error_code ignored;
        fs::remove(out / "result.pending", ignored);
        fs::remove(out / "weights.json", ignored);
        fs::remove(out / "proof.json", ignored);
        fs::remove(out / "inputs.json", ignored);
        fs::remove(out, ignored);
        throw;
    }
}

struct WeightAnalysis {
    std::string status, reason, proof;
    std::size_t regimes{};
};

WeightAnalysis verify_weights(const v::Inputs& inputs, const std::string& input_text) {
    std::string candidate;
    try {
        candidate = contour_motion_weights_certificate(inputs);
    } catch (const MotionWeightsUnavailable& e) {
        return {"unavailable", e.what(), {}};
    }
    const auto verdict = v::verify_serialized(input_text, candidate);
    if (!verdict.accepted)
        return {"rejected", verdict.reason, {}};
    const auto count = j::parse(candidate).at("proof").at("regimes").as_array().size();
    return {"certified", verdict.reason, std::move(candidate), count};
}

int compare(const fs::path& before_path, const fs::path& after_path, GlyphId before_gid,
            GlyphId after_gid, const fs::path& out, bool request_weights) {
    if (fs::exists(fs::symlink_status(out)))
        throw std::invalid_argument("Output path already exists: " + out.string());
    v::Inputs inputs;
    inputs.left = read_selection(before_path, before_gid);
    inputs.right = read_selection(after_path, after_gid);
    inputs.comparison_upm = inputs.left.raw.units_per_em;
    inputs.mapping = "explicit-gid-pair";
    const std::string input_text = v::encode_inputs(inputs);
    const MotionLimits limits;
    const auto result = minimum_contour_motion(inputs.left.raw, inputs.right.raw, limits);
    const std::string producer_status = motion_status_name(result.status);
    std::string status = producer_status;
    std::string reason = result.reason;
    std::string verifier = "no_claim";
    std::string proof;
    if (result.status == MotionStatus::certified) {
        try {
            auto candidate = v::encode_motion(inputs, result);
            const auto verdict = v::verify_serialized(input_text, candidate);
            if (verdict.accepted) {
                proof = std::move(candidate);
                verifier = "accepted";
            } else {
                status = "unverified";
                reason = verdict.reason;
                verifier = "rejected";
            }
        } catch (const std::exception& e) {
            status = "unverified";
            reason = e.what();
            verifier = "encoding_failed";
        }
    }
    j::object report{
        {"schema", "glyphometry.contour-motion-result/1"},
        {"model", "directed-control-cycles/1"},
        {"objective", "sum-squared-translation/1"},
        {"before_sha256", inputs.left.source_sha256}, {"after_sha256", inputs.right.source_sha256},
        {"before_gid", before_gid}, {"after_gid", after_gid},
        {"before_upm", inputs.left.raw.units_per_em}, {"after_upm", inputs.right.raw.units_per_em},
        {"before_frame", inputs.left.raw.frame}, {"after_frame", inputs.right.raw.frame},
        {"before_contours", inputs.left.raw.contours.size()},
        {"after_contours", inputs.right.raw.contours.size()},
        {"producer_status", producer_status}, {"status", status}, {"reason", reason},
        {"work", result.work}, {"verifier", verifier},
        {"limits", j::object{{"max_contours", limits.max_contours},
                             {"max_segments", limits.max_segments},
                             {"max_work", limits.max_work},
                             {"max_coordinate_bits", limits.max_coordinate_bits}}},
        {"minimum_cost", nullptr}, {"minimum_cost_units", "squared_font_units"},
        {"delta_units", "font_units"}, {"unique", nullptr}, {"optimal_edges", j::array{}}
    };
    const bool unique = result.optimal_edges.size() == result.assignment.size();
    if (!proof.empty()) {
        report.at("minimum_cost") = result.minimum_cost.str();
        report.at("unique") = unique;
        auto& edges = report.at("optimal_edges").as_array();
        edges.reserve(result.optimal_edges.size());
        for (const auto& edge : result.optimal_edges)
            edges.emplace_back(j::array{edge.before, edge.after, edge.delta.x.str(), edge.delta.y.str()});
    }
    WeightAnalysis weights;
    if (request_weights) {
        if (proof.empty())
            weights = {"unavailable", "Primary contour motion has no verified certificate", {}};
        else
            weights = verify_weights(inputs, input_text);
        report.emplace("weights_status", weights.status);
        report.emplace("weights_reason", weights.reason);
        if (!weights.proof.empty())
            report.emplace("weights_regimes", weights.regimes);
    }
    save(out, input_text, j::serialize(report), proof, weights.proof);
    std::cout << "GID " << before_gid << " to GID " << after_gid << ", " << status << '\n';
    if (proof.empty()) {
        std::cout << reason << '\n';
        return 3;
    }
    std::cout << "Minimum sum of squared translations " << result.minimum_cost << " font units squared\n"
              << (unique ? "One optimal assignment\n" : "Multiple optimal assignments\n")
              << "Optimal contour pairs (before, after, dx, dy in font units)\n";
    for (const auto& edge : result.optimal_edges)
        std::cout << edge.before << ' ' << edge.after << ' ' << edge.delta.x << ' ' << edge.delta.y << '\n';
    if (request_weights) {
        if (weights.status == "certified")
            std::cout << "Verified " << weights.regimes << " optimal cost lines and their weight ranges in weights.json\n";
        else {
            std::cerr << "Directional weight analysis " << weights.status << ": " << weights.reason << '\n';
            return weights.status == "unavailable" ? 3 : 2;
        }
    }
    return 0;
}
}

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << usage;
        return 0;
    }
    const bool request_weights = argc == 7 && std::string_view(argv[6]) == "--weights";
    if (argc != 6 && !request_weights) {
        std::cerr << usage;
        return 2;
    }
    return compare(argv[1], argv[2], parse_gid(argv[3]), parse_gid(argv[4]), argv[5], request_weights);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 2;
}
