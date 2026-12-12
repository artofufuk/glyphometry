#include <glyphometry/font.hpp>
#include <glyphometry/ink_verifier.hpp>
#include <boost/json.hpp>

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace json = boost::json;

bool check_area(const Outline &outline, const MeasureInterval &interval, std::size_t &controls) {
    const auto exact = fill_moments(outline);
    if (exact.stop != FillStop::complete)
        return true;
    ++controls;
    return interval.lower <= exact.moments.area && exact.moments.area <= interval.upper;
}

int run(const Font &left, const Font &right, const json::object &report) {
    if (left.units_per_em() != right.units_per_em() ||
        json::value_to<std::string>(report.at("left").at("sha256")) != left.sha256() ||
        json::value_to<std::string>(report.at("right").at("sha256")) != right.sha256())
        throw std::runtime_error("unexpected font pair");
    std::size_t count{}, verified{}, exact{}, changed{}, checks{};
    std::cout << "left_gid\tright_gid\tleaves\tjoint_error\tremoved\tshared\tadded\tstatus\n";
    for (const auto &pair : report.at("pairs").as_array()) {
        if (pair.at("decision") != "equal" && pair.at("decision") != "different")
            continue;
        const auto l = json::value_to<GlyphId>(pair.at("left").at("gid"));
        const auto r = json::value_to<GlyphId>(pair.at("right").at("gid"));
        const auto a = left.outline(l), b = right.outline(r);
        ++count;
        auto result = compare_ink(a, b);
        std::cout << l << '\t' << r << '\t' << result.stats.certificate_pieces << '\t';
        if (!result.certificate) {
            std::cout << "-\t-\t-\t-\tno certificate\n";
            continue;
        }
        const auto &p = *result.certificate;
        std::cout << p.joint_error << '\t' << p.removed << '\t' << p.shared << '\t' << p.added << '\t';
        auto verdict = verification::verify_ink_json(a, b, encode_ink(p));
        const auto delta = p.area(RegionOp::symmetric_difference);
        if (!verdict.accepted)
            std::cout << verdict.reason;
        else if (!result.target_met)
            std::cout << "width exceeded";
        else if (!check_area(a, p.area(RegionOp::left), checks) || !check_area(b, p.area(RegionOp::right), checks))
            std::cout << "moment mismatch";
        else if (pair.at("decision") == "equal" ? delta.upper != 0 : delta.lower <= 0)
            std::cout << "unconfirmed decision";
        else {
            ++verified;
            exact += p.joint_error == 0;
            changed += delta.lower > 0;
            std::cout << "verified";
        }
        std::cout << '\n';
    }
    const auto &summary = report.at("summary");
    const auto expected =
        json::value_to<std::size_t>(summary.at("equal")) + json::value_to<std::size_t>(summary.at("different"));
    std::cerr << "pairs " << count << "  verified " << verified << "  exact " << exact << "  different " << changed
              << "  moment checks " << checks << '\n';
    return count && count == verified && count == expected ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 4)
            throw std::invalid_argument("usage: glyphometry-ink-corpus left.ttf right.ttf scan.json");
        std::ifstream in(argv[3]);
        if (!in)
            throw std::runtime_error("cannot open scan report");
        const std::string bytes((std::istreambuf_iterator<char>(in)), {});
        return run(Font(argv[1]), Font(argv[2]), json::parse(bytes).as_object());
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
