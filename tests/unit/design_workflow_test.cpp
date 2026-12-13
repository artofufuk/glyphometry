#include "design.hpp"
#include <glyphometry/glyph_math.hpp>

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::mcp;
using Object = j::object;
using Array = j::array;

void require(bool good, const char *what) {
    if (!good)
        throw std::runtime_error(what);
}
template<class F>
void rejected(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("Expected rejection");
}
Object params(const char *path) {
    std::ifstream input(path);
    std::string file{std::istreambuf_iterator<char>(input), {}};
    return j::parse(file).as_object().at("arguments").as_object();
}

void review(const Fonts &fonts, const Object &recipe) {
    Studio session(fonts);
    const auto call = [&](const char *tool, const Object &args) { return session.call(tool, args, {}); };
    const auto opened = call("open_design", recipe.at("design").as_object());
    const auto project = opened.fields.at("project");
    const auto before = call("read_design", {{"full", true}}).fields.at("design");
    const auto stage = [&](const Array &edits, unsigned rev = 1) {
        return call("preview_edits", {{"project", project}, {"revision", rev}, {"edits", edits}}).fields.at("proposal");
    };
    const auto change = Object{{"op", "advance"}, {"codepoint", 65}, {"advance", 642}};
    const auto invalid = Object{{"op", "control"}, {"codepoint", 65}, {"segment", 0}, {"contour", 0},
                                {"control", 0}, {"x", 10}, {"y", 5}};
    const auto ticket = stage(recipe.at("edits").as_array());
    rejected([&] { (void)stage({change, invalid}); });
    require(before == call("read_design", {{"full", true}}).fields.at("design"), "Partial write");
    auto proof = recipe.at("proof").as_object();
    proof["proposal"] = ticket;
    const auto trial = call("proof_text", proof);
    require(!trial.png.empty() && !trial.svg.empty(), "Proposal lost on failed batch");
    const auto commit = Object{{"project", project}, {"revision", 1}, {"proposal", ticket}};
    require(call("commit_edits", commit).fields.at("revision") == 2, "Commit did not advance revision");
    rejected([&] { call("commit_edits", commit); });
    const auto saved = call("export_design", {{"revision", 2}});
    const auto isolated = call("run_recipe", recipe);
    require(saved.ttf == isolated.ttf && saved.ufo == isolated.ufo && isolated.png == trial.png, "Recipe replay differs");
    require(FontFace(saved.ttf).table("GPOS").has_value(), "Missing pair positioning");
    const auto font = Font(saved.ttf);
    require(font.outline(font.glyph_id(304).value()).contours.size() == 2, "Composed glyph");
    const auto inspect = call("inspect_glyph", {{"codepoint", 79}, {"rows", Array{350}}, {"columns", Array{372}}});
    const auto &rows = inspect.fields.at("approximateSlices").as_array();
    require(rows[0].as_object().at("ink").as_array()[0].as_array()[2].as_double() == 160.0, "Stem width");
    require(rows[1].as_object().at("ink").as_array()[0].as_array()[2].as_double() == 138.0, "Bowl width");
    const auto study = call("space_text", {{"text", "AVA"}, {"reference", "NN"}, {"minimum", 36}});
    const auto &pair = study.fields.at("pairs").as_array()[0].as_object();
    require(pair.at("suggested") == -160 && pair.at("horizontalLowerAfter") == "116", "Reference rhythm");
    const auto limited = call("space_text", {{"text", "AV"}, {"target", 10}, {"minimum", 50}});
    require(limited.fields.at("pairs").as_array()[0].as_object().at("suggested") == -226, "Minimum projection");
    const auto skipped = call("space_text", {{"text", "A "}, {"target", 10}, {"minimum", 50}});
    require(skipped.fields.at("edits").as_array().empty(), "Blank pair must be unresolved");
    const auto audit = call("audit_design", {{"text", "AVA!"}});
    require(audit.fields.at("missing").as_array()[0] == 33, "Missing coverage");
    require(call("undo_edit", {{"revision", 2}}).fields.at("revision") == 3, "Undo revision");
    require(call("read_design", {{"full", true}}).fields.at("design") == before, "Undo content");
    require(call("redo_edit", {{"revision", 3}}).fields.at("revision") == 4, "Redo revision");
    require(call("export_design", {{"revision", 4}}).ttf == saved.ttf, "Redo bytes");
    const auto p1 = stage({change}, 4);
    const auto p2 = stage({Object{{"op", "kern"}, {"left", 65}, {"right", 86}, {"adjustment", -44}}}, 4);
    require(p1 != p2, "Proposal identity");
    rejected([&] { call("commit_edits", {{"proposal", p1}, {"revision", 4}}); });
    std::stop_source stopped;
    stopped.request_stop();
    rejected([&] { session.call("commit_edits", {{"proposal", p2}, {"revision", 4}}, stopped.get_token()); });
    const auto other = call("open_design", j::parse(saved.project).as_object().at("arguments").as_object()).fields.at("project");
    require(project != other && call("list_designs", {}).fields.at("designs").as_array().size() == 2, "Distinct projects");
    rejected([&] { call("read_design", {}); });
    rejected([&] { call("commit_edits", {{"project", other}, {"proposal", p2}, {"revision", 1}}); });
    require(call("export_design", {{"project", other}, {"revision", 1}}).ufo == saved.ufo, "Reloaded UFO changed");
    call("close_design", {{"project", other}, {"revision", 1}});
    rejected([&] { call("read_design", {{"project", other}}); });
    const auto current = call("commit_edits", {{"project", project}, {"proposal", p2}, {"revision", 4}});
    require(current.fields.at("revision") == 5, "Cross-project mutation");
    const auto batch = j::parse(R"([
        {"op":"rename","family":"İz Test","postscriptName":"IzTest-Regular"},
        {"op":"metrics","ascent":940,"descent":-200,"tolerance":1.5},
        {"op":"advance","codepoint":65,"advance":720},
        {"op":"anchor","codepoint":65,"name":"top","x":350,"y":701},
        {"op":"kern","left":65,"right":65,"adjustment":-12},
        {"op":"remap","codepoint":65,"newCodepoint":66}
    ])").as_array();
    const auto prior = stage(batch, 5);
    const Object outdated{{"revision", 5}, {"proposal", prior}};
    rejected([&] { call("discard_edits", {{"revision", 4}, {"proposal", prior}}); });
    require(call("discard_edits", outdated).fields.at("revision") == 5, "Discard moved revision");
    require(!call("read_design", {}).fields.contains("pendingProposal"), "Still staged");
    const auto fresh = stage(batch, 5);
    require(fresh != prior, "Restaging revived a discarded proposal");
    rejected([&] { call("commit_edits", outdated); });
    rejected([&] { call("review_edits", outdated); });
    rejected([&] { call("review_edits", {{"revision", 5}}); });
    rejected([&] { stage({Object{{"op","remap"},{"codepoint",65},{"newCodepoint",86}}}, 5); });
    rejected([&] { stage({Object{{"op","metrics"},{"descent",12}}}, 5); });
    require(call("read_design", {}).fields.at("pendingProposal") == fresh, "Lost pending proposal");
    const Object next{{"revision", 5}, {"proposal", fresh}};
    const auto delta = call("review_edits", next).fields;
    require(delta.at("ascent") == 940 && delta.at("descent") == -200 &&
            delta.at("postscriptName") == "IzTest-Regular" && delta.at("tolerance") == 1.5 &&
            !delta.at("kerningDiff").as_object().at("removed").as_array().empty(), "Incomplete review");
    const auto selection = call("read_design", {{"proposal", fresh}, {"codepoints", Array{66}}}).fields;
    require(selection.at("selectedAnchors").as_array().size() == 1 &&
            selection.at("glyphs").as_array().front().as_object().at("advance") == 720, "Remapped source");
    bool self = false;
    for (const auto &pair : selection.at("relatedKerning").as_array())
        self |= pair.as_object().at("left") == 66 && pair.as_object().at("right") == 66;
    require(self, "Missing remapped pair");
    auto trial_export = call("preflight_export", next);
    require(trial_export.ttf.empty() && trial_export.project.empty() && trial_export.ufo.empty() &&
            trial_export.fields.at("designSha256") == delta.at("designSha256"), "Unexpected preflight");
    rejected([&] { call("export_design", next); });
    call("commit_edits", next);
    auto pins = Object{{"revision", 6}, {"expectedSha256", trial_export.fields.at("sha256")},
                       {"expectedDesignSha256", delta.at("designSha256")}};
    require(!call("export_design", pins).ttf.empty(), "Pinned export");
    pins["format"] = "source";
    rejected([&] { call("export_design", pins); });
    pins["format"] = "ttf";
    pins["expectedDesignSha256"] = delta.at("beforeDesignSha256");
    rejected([&] { call("export_design", pins); });
    pins.erase("expectedDesignSha256");
    pins["expectedSha256"] = std::string(64, '0');
    rejected([&] { call("export_design", pins); });
}

void checked_exports(const Fonts &fonts, const Object &recipe) {
    Studio session(fonts);
    const auto call = [&](const char *tool, const Object &args) { return session.call(tool, args, {}); };
    const auto &design = recipe.at("design").as_object();
    const auto project = call("open_design", design).fields.at("project");
    const Object preview{{"project", project}, {"revision", 1}, {"edits", recipe.at("edits")}};
    auto prepare = [&] {
        const auto proposed = call("preview_edits", preview).fields.at("proposal");
        Object request{{"project", project}, {"revision", 1}, {"proposal", proposed}, {"format", "all"}};
        const auto planned = call("preflight_export", request);
        require(planned.ttf.empty() && planned.ufo.empty() && planned.project.empty() &&
                planned.markdown.empty(), "Preflight returned files");
        const auto &manifest = planned.fields.at("manifest").as_object();
        require(manifest.at("revision") == 2 && manifest.at("proposal") == proposed &&
                manifest.at("project") == project && manifest.at("files").as_array().size() == 3,
                "Wrong staged export identity");
        return planned.fields;
    };
    const auto prior = prepare();
    const auto plan = prepare();
    require(plan.at("contentSha256") == prior.at("contentSha256") &&
            plan.at("manifestSha256") != prior.at("manifestSha256"), "Restaged proposal identity");
    Object pins{{"project", project}, {"revision", 2}, {"format", "all"},
                {"expectedManifestSha256", plan.at("manifestSha256")}};
    rejected([&] { call("export_checked", pins); });
    call("commit_edits", {{"project", project}, {"revision", 1}, {"proposal", plan.at("proposal")}});
    const auto files = call("export_checked", pins);
    require(files.fields.at("manifest") == plan.at("manifest") &&
            files.fields.at("contentSha256") == plan.at("contentSha256"), "Preflight changed after commit");
    const auto &rows = plan.at("manifest").as_object().at("files").as_array();
    const auto row = [&](unsigned i, const char *name, std::size_t bytes, const char *field) {
        const auto &entry = rows.at(i).as_object();
        require(bytes && entry.at("name") == name && entry.at("bytes") == bytes &&
                entry.at("sha256") == files.fields.at(field), "Artifact digest or length");
    };
    row(0, "font.ttf", files.ttf.size(), "sha256");
    row(1, "project.json", files.project.size(), "projectSha256");
    row(2, "source.ufoz", files.ufo.size(), "ufoSha256");
    for (const auto *key : {"project", "revision", "format", "expectedManifestSha256"}) {
        auto bad = pins;
        bad.erase(key);
        rejected([&] { call("export_checked", bad); });
    }
    auto bad = pins;
    bad["expectedManifestSha256"] = prior.at("manifestSha256");
    rejected([&] { call("export_checked", bad); });
    bad["expectedManifestSha256"] = std::string(64, 'F');
    rejected([&] { call("export_checked", bad); });
    bad = pins;
    bad["format"] = "source";
    rejected([&] { call("export_checked", bad); });
    auto current = Object{{"project", project}, {"revision", 2}, {"format", "source"}};
    const auto source = call("preflight_export", current).fields;
    require(!source.contains("sha256") && source.at("manifest").as_object().at("files").as_array().size() == 2,
            "Source-only plan compiled a TTF");
    current["expectedManifestSha256"] = source.at("manifestSha256");
    const auto original = call("export_checked", current);
    require(original.ttf.empty() && original.ufo == files.ufo && original.project == files.project, "Source bytes");
    const auto data = j::parse(files.project).as_object().at("arguments").as_object();
    const auto a = call("open_design", data).fields.at("project");
    const auto b = call("open_design", data).fields.at("project");
    const auto reload = call("preflight_export", {{"project", a}, {"revision", 1}, {"format", "source"}}).fields;
    require(reload.at("contentSha256") == source.at("contentSha256") &&
            reload.at("designSha256") == source.at("designSha256"), "Reload changed source identity");
    current["project"] = b;
    current["revision"] = 1;
    current["expectedManifestSha256"] = reload.at("manifestSha256");
    rejected([&] { call("export_checked", current); });
    call("undo_edit", {{"project", project}, {"revision", 2}});
    call("redo_edit", {{"project", project}, {"revision", 3}});
    pins["revision"] = 4;
    rejected([&] { call("export_checked", pins); });
    const auto ttf = call("preflight_export", {{"project", project}, {"revision", 4}, {"format", "ttf"}}).fields;
    pins["format"] = "ttf";
    pins["expectedManifestSha256"] = ttf.at("manifestSha256");
    const auto font = call("export_checked", pins);
    require(font.ttf == files.ttf && font.project.empty() && font.ufo.empty(), "Unexpected TTF content");
}

void geometry(const Fonts &fonts, Object input) {
    auto d = read_design(input, true);
    const auto apply = [&](const char *s) {
        auto candidate = d;
        edit(candidate, j::parse(s).as_array(), fonts, {});
        d = std::move(candidate);
    };
    const auto original = serialize_design(d);
    apply(R"([{"op":"split","codepoint":65,"contour":0,"segment":0,"t":0.5},
              {"op":"merge","codepoint":65,"contour":0,"segment":1}])");
    require(serialize_design(d) == original, "Exact seam recovery");
    apply(R"([{"op":"reverse","codepoint":65,"contour":0},
              {"op":"reverse","codepoint":65,"contour":0}])");
    require(serialize_design(d) == original, "Double reverse");
    apply(R"([{"op":"move_node","codepoint":79,"contour":0,"segment":0,"x":373,"y":712}])");
    const auto &path = letter(d, 79).outline.contours[0];
    require(path[0][1].x == 579 && path.back()[2].x == 167, "Incident handles must follow the node");
    apply(R"([{"op":"control","codepoint":79,"contour":0,"segment":0,"control":1,"x":705,"y":562}])");
    require(letter(d, 79).outline.contours[0][0][2] == Point{705, 562}, "Control edit");
    apply(R"([{"op":"clone","source":73,"codepoint":49},
              {"op":"transform","codepoint":49,"matrix":[1,0,0,1,14,0]},
              {"op":"mix","codepoint":49,"other":73,"t":0.5}])");
    require(letter(d, 49).outline.contours[0][0][0].x == 69, "Interpolated origin");
    apply(R"([{"op":"boolean","codepoint":49,"other":73,"mode":"intersect","snap":true},
              {"op":"direction","codepoint":49}])");
    require(signed_area(letter(d, 49).outline) == -149 * 700, "Intersection area");
    apply(R"([{"op":"kern","left":49,"right":73,"adjustment":-10},
              {"op":"anchor","codepoint":49,"name":"top","x":0,"y":700},
              {"op":"remove","codepoint":49}])");
    require(d.kerning.empty() && d.anchors.empty(), "Dangling references");
    apply(R"([{"op":"draw","glyph":{"codepoint":33,"advance":400,"contours":[[[0,0],[0,300],[200,300],[200,0]]]}}])");
    require(letter(d, 33).advance == 400, "Fresh drawing");
    rejected([&] { apply(R"([{"op":"transform","codepoint":33,"matrix":[0,0,0,1,0,0]}])"); });
    input["glyphs"] = Array{};
    d = read_design(input, true);
    apply(R"([{"op":"import","font":"raleway","location":{"wght":500},"text":"AVAVA"}])");
    require(d.letters.size() == 2 && d.letters.front().outline.units_per_em == 1000, "Scaled variable import");
    rejected([&] { apply(R"([{"op":"import","font":"raleway","text":"A"}])"); });
    rejected([&] { apply(R"([{"op":"import","font":"raleway","text":"O","location":{"wght":901}}])"); });
}
} // namespace

int main(int argc, char **argv) try {
    require(argc == 3, "Expected recipe and font");
    Fonts fonts;
    fonts.try_emplace("raleway", std::filesystem::path(argv[2]));
    const auto job = params(argv[1]);
    review(fonts, job);
    checked_exports(fonts, job);
    geometry(fonts, job.at("design").as_object());
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
