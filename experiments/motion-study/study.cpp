#include "../natural-corpus/common.hpp"
#include <glyphometry/motion.hpp>
#include <glyphometry/motion_evidence.hpp>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <optional>

namespace {
using namespace nc;
using Clock = std::chrono::steady_clock;

const std::string selection_hash = "609d29cbb0a3a486311978a719af63c55f889e64054eaf09eec0efead3c8cdcd";
const std::map<std::string, std::string> previous_scan_hashes{
    {"historical", "524bd6339ad162ad63c3a53970521941ac4c0624233a2a7fc989f8ea41e1c203"},
    {"bangers", "0a326e876d7f1c025ebdeb32068a671fcf687cb6ba50ebbe24e756bac5976575"}};

void write_file(const fs::path &path, const std::string &text) {
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << text;
    out.close();
}

std::string panel_id(const std::string &cohort, const j::value &row, std::set<std::string> &seen) {
    if (cohort == "bangers") {
        auto fill = str(row.at("decision"));
        if (seen.insert(fill).second) return "bangers-first-" + fill;
    } else {
        const auto name = str(row.at("left").at("name"));
        if (name == "uni06BD.init") return "development-initial";
        if (name == "uni06BD.medi") return "heldout-medial";
        for (const auto &mapping : row.at("mappings").as_array()) {
            if (mapping == "U+20BA") return "heldout-lira";
            if (mapping == "U+00D6") return "heldout-odiaeresis";
        }
    }
    return {};
}

void tally(j::object &table, const std::string &key, const std::string &status) {
    if (!table.contains(key)) table[key] = j::object{};
    count(table[key].as_object(), status);
}

j::object study(const fs::path &source, const fs::path &out, const std::string &cohort, bool replay) {
    Sources fonts(source, cohort, source / "evidence/natural-corpus/panel.json");
    const auto previous = bytes(source / "evidence/natural-release/standard" / (cohort + ".json"));
    require(hash(previous) == previous_scan_hashes.at(cohort), "Prior release inventory digest mismatch");
    auto released_scan = j::parse(previous).as_object();
    const auto &released_rows = released_scan.at("pairs").as_array();
    const auto &ordered = fonts.scan.at("pairs").as_array();
    require(released_rows.size() == ordered.size(), "Prior release inventory length mismatch");
    auto row_file = out / (cohort + ".jsonl");
    std::ifstream stored;
    std::ofstream generated;
    if (replay) {
        stored.open(row_file, std::ios::binary);
        require(bool(stored), "Cannot open paired records");
    } else {
        generated.open(row_file, std::ios::binary);
        generated.exceptions(std::ios::badbit | std::ios::failbit);
    }

    j::object statuses, frozen_cross, release_cross, distributions, reasons;
    j::array examples;
    std::set<std::string> bangers_strata;
    unsigned accepted = 0, rejected = 0, zero = 0, positive = 0, ambiguous = 0;
    bool first_tie = true;
    const auto start = Clock::now();
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const auto &pair = ordered[i];
        const auto [a, b] = scan_key(pair);
        require(scan_key(released_rows[i]) == Key{a,b}, "Frozen GID order changed");
        const auto frozen = str(pair.at("decision"));
        const auto released = str(released_rows[i].at("decision"));
        auto selected = panel_id(cohort, pair, bangers_strata);
        j::object row{{"before_gid", a}, {"after_gid", b}, {"before_name", pair.at("left").at("name")},
                      {"frozen_fill", frozen}, {"natural_050_fill", released}, {"cost", nullptr},
                      {"optimal_edges", nullptr}, {"unique", nullptr}, {"certificate", nullptr}};
        std::string input_json, wire;
        std::optional<v::Inputs> inputs;
        try {
            inputs = fonts.inputs(pair);
        } catch (const Unsupported &e) {
            row["status"] = "reader_unsupported";
            row["reason"] = e.what();
        }
        if (replay) {
            std::string line;
            require(bool(std::getline(stored, line)), "Missing paired record");
            auto original = j::parse(line).as_object();
            for (const auto key : {"before_gid", "after_gid", "before_name", "frozen_fill", "natural_050_fill"})
                require(row.at(key) == original.at(key), "Recorded pair or denominator mismatch");
            if (!inputs)
                require(original.at("status") == "reader_unsupported", "Missing source outline");
            row = std::move(original);
            if (row.at("status") == "certified") {
                require(inputs.has_value(), "Claim without source outline");
                input_json = v::encode_inputs(*inputs);
                wire = j::serialize(row.at("certificate"));
            } else {
                require(row.at("cost").is_null() && row.at("unique").is_null() &&
                        row.at("optimal_edges").is_null() && row.at("certificate").is_null(),
                        "Uncertified record contains a numerical claim");
            }
        } else if (inputs) {
            const auto result = minimum_contour_motion(inputs->left.raw, inputs->right.raw);
            row["before_contours"] = inputs->left.raw.contours.size();
            row["after_contours"] = inputs->right.raw.contours.size();
            row["status"] = motion_status_name(result.status);
            row["reason"] = result.reason;
            row["work"] = result.work;
            if (result.status == MotionStatus::certified) {
                input_json = v::encode_inputs(*inputs);
                wire = v::encode_motion(*inputs, result);
                row["cost"] = result.minimum_cost.str();
                row["optimal_edges"] = result.optimal_edges.size();
                row["unique"] = result.optimal_edges.size() == result.assignment.size();
                row["certificate"] = j::parse(wire);
            }
        }

        auto status = str(row.at("status"));
        count(statuses, status);
        count(reasons, str(row.at("reason")));
        tally(frozen_cross, frozen, status);
        tally(release_cross, released, status);
        if (inputs) {
            require(row.at("before_contours").to_number<std::size_t>() == inputs->left.raw.contours.size() &&
                    row.at("after_contours").to_number<std::size_t>() == inputs->right.raw.contours.size(),
                    "Contour count mismatch");
        }
        if (!wire.empty()) {
            const auto verdict = v::verify_serialized(input_json, wire);
            row["verifier"] = verdict.accepted ? "accepted" : "rejected";
            if (verdict.accepted) ++accepted;
            else {
                ++rejected;
                row["verifier_reason"] = verdict.reason;
                std::cerr << cohort << ' ' << a << '/' << b << " rejected: " << verdict.reason << '\n';
            }
            const auto &proof = row.at("certificate").at("proof");
            const auto &edges = proof.at("optimal_edges").as_array();
            const bool tied = edges.size() != inputs->left.raw.contours.size();
            require(row.at("cost") == proof.at("cost") && row.at("unique").as_bool() == !tied &&
                    row.at("optimal_edges").to_number<std::size_t>() == edges.size(), "Reported claim mismatch");
            const bool moved = row.at("cost") != "0";
            if (moved) ++positive; else ++zero;
            if (tied) ++ambiguous;
            tally(distributions, released, moved ? "positive_cost" : "zero_cost");
            if (tied && first_tie) {
                if (selected.empty()) selected = cohort + "-first-tie";
                row["first_tie_in_corpus"] = true;
                first_tie = false;
            }
        } else {
            row["verifier"] = "no_claim";
        }
        if (!selected.empty()) {
            j::object picked = row;
            picked.erase("certificate");
            picked["id"] = selected;
            if (!wire.empty()) {
                picked["optimal_edge_rows"] = row.at("certificate").at("proof").at("optimal_edges");
                if (!replay) {
                    auto folder = out / "panel" / selected;
                    fs::create_directories(folder);
                    write_file(folder / "inputs.json", input_json);
                    write_file(folder / "proof.json", wire);
                }
            }
            examples.emplace_back(std::move(picked));
        }
        if (!replay) generated << j::serialize(row) << '\n';
    }
    if (replay) {
        std::string extra;
        require(!std::getline(stored, extra) && stored.eof(), "Trailing record or read failure");
    } else generated.close();

    const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    std::cout << (replay ? "replay " : "generate ") << cohort << " paired=" << ordered.size()
              << " accepted=" << accepted << " rejected=" << rejected << " elapsed_s=" << elapsed << '\n';
    return {{"inventory_sha256", fonts.corpus.scan_hash}, {"natural_050_inventory_sha256", previous_scan_hashes.at(cohort)},
            {"font_sha256", j::array{fonts.left.sha256(), fonts.right.sha256()}},
            {"units_per_em", fonts.left.units_per_em()}, {"paired_denominator", ordered.size()},
            {"unpaired_left", fonts.scan.at("summary").at("unpaired_left")},
            {"unpaired_right", fonts.scan.at("summary").at("unpaired_right")},
            {"by_status", statuses}, {"by_reason", reasons}, {"frozen_fill_by_status", frozen_cross},
            {"natural_050_fill_by_status", release_cross}, {"natural_050_fill_by_cost", distributions},
            {"certificates_accepted", accepted}, {"certificates_rejected", rejected},
            {"certified_zero_cost", zero}, {"certified_positive_cost", positive},
            {"multiple_optimal_bijections", ambiguous}, {"panel", examples}};
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 4) throw std::invalid_argument("Expected run or replay, source directory, results directory");
        const std::string mode = argv[1];
        const bool replay = mode == "replay";
        require(replay || mode == "run", "Unknown experiment mode");
        fs::path source = argv[2], out = argv[3];
        require(hash(bytes(source / "experiments/motion-study/selection.txt")) == selection_hash, "Selection hash mismatch");
        if (!replay) require(fs::create_directory(out), "Results directory already exists");
        j::object report{{"schema", "glyphometry.motion-study/1"}, {"selection_sha256", selection_hash}};
        for (const auto &cohort : {"historical", "bangers"}) report[cohort] = study(source, out, cohort, replay);
        if (replay) require(j::parse(bytes(out / "summary.json")) == report, "Summary differs on replay");
        else save(out / "summary.json", report);
        for (const auto &cohort : {"historical", "bangers"})
            require(report.at(cohort).at("certificates_rejected").to_number<unsigned>() == 0, "Rejected certificate");
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
