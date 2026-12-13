#include "design.hpp"

namespace glyphometry::mcp {
namespace {
using Object = j::object;
using Array = j::array;

Object shape(const char *type) { return {{"type", type}}; }
Object integer(int lo, int hi) { return {{"type", "integer"}, {"minimum", lo}, {"maximum", hi}}; }
Object sequence(const Object &items, unsigned lo, unsigned hi) {
    return {{"type", "array"}, {"items", items}, {"minItems", lo}, {"maxItems", hi}};
}
Object record(Object properties, Array required) {
    return {{"type", "object"}, {"properties", std::move(properties)}, {"required", std::move(required)},
            {"additionalProperties", false}};
}

Object operations(const Object &design) {
    const auto &glyph = design.at("glyphs").as_object().at("items").as_object();
    const auto cp = integer(32, 0x10ffff);
    const auto n = integer(0, 4095);
    const auto str = shape("string");
    const Object unit{{"type", "number"}, {"minimum", 0}, {"maximum", 1}, {"multipleOf", 1.0 / 65536}};
    const Object coord{{"type", "number"}, {"minimum", -32768}, {"maximum", 32767}, {"multipleOf", 1.0 / 64}};
    Array options;
    const auto add = [&](const char *op, Object properties, const char *help, Object optional = {}) {
        properties["op"] = Object{{"const", op}, {"type", "string"}};
        Array required;
        for (const auto &p : properties)
            required.emplace_back(p.key());
        properties["snap"] = shape("boolean");
        for (const auto &p : optional)
            properties[p.key()] = p.value();
        auto schema = record(std::move(properties), std::move(required));
        schema["description"] = help;
        options.push_back(std::move(schema));
    };
    add("rename", {{"family", design.at("family")}, {"postscriptName", design.at("postscriptName")}},
        "Set family and PostScript names together.");
    add("metrics", {}, "Set at least one global vertical metric or the TrueType fitting tolerance.",
        {{"ascent", design.at("ascent")}, {"descent", design.at("descent")}, {"tolerance", design.at("tolerance")}});
    options.back().as_object()["anyOf"] = Array{Object{{"required", Array{"ascent"}}},
        Object{{"required", Array{"descent"}}}, Object{{"required", Array{"tolerance"}}}};
    add("remap", {{"codepoint", cp}, {"newCodepoint", cp}},
        "Move a glyph to an unused scalar. Update all its anchor and kerning references.");
    add("draw", {{"glyph", glyph}}, "Add a glyph. Use replace to redraw it, preserving anchors and pair references.",
        {{"replace", shape("boolean")}});
    add("import", {{"font", str}, {"text", str}}, "Copy unique unhinted glyphs from a registered source you may use. "
        "Scale to this em, snap to 1/64 and round advances. No overwrite.",
        {{"location", Object{{"type", "object"}, {"additionalProperties", shape("number")}}}});
    add("clone", {{"codepoint", cp}, {"source", cp}}, "Copy source geometry, width and anchors into an unused codepoint.");
    add("remove", {{"codepoint", cp}}, "Delete a glyph, its anchors and all affected kerning pairs.");
    add("advance", {{"codepoint", cp}, {"advance", integer(0, 65535)}}, "Set the advance without moving ink.");
    add("transform", {{"codepoint", cp}, {"matrix", sequence(shape("number"), 6, 6)}},
        "Transform all controls and anchors in [xx,xy,yx,yy,dx,dy] order. Advance is unchanged.");
    for (auto op : {"reverse", "delete_contour"})
        add(op, {{"codepoint", cp}, {"contour", n}}, "Select a zero-based contour.");
    add("move_node", {{"codepoint", cp}, {"contour", n}, {"segment", n}, {"x", coord}, {"y", coord}},
        "Set the start node of a segment and translate both incident handles by the same displacement.");
    add("control", {{"codepoint", cp}, {"contour", n}, {"segment", n}, {"control", integer(0, 1)},
        {"x", coord}, {"y", coord}}, "Set one absolute off-curve control. The first is index 0.");
    add("split", {{"codepoint", cp}, {"contour", n}, {"segment", n}, {"t", unit}},
        "Split at an interior t on the 16.16 grid. The result must fit the 1/64 grid unless snap is true.");
    add("merge", {{"codepoint", cp}, {"contour", n}, {"segment", n}}, "Remove the start node only for an exact subdivision.");
    add("anchor", {{"codepoint", cp}, {"name", str}, {"x", coord}, {"y", coord}}, "Set a named attachment point.");
    add("drop_anchor", {{"codepoint", cp}, {"name", str}}, "Remove one named anchor.");
    add("attach", {{"codepoint", cp}, {"mark", cp}, {"baseAnchor", str}, {"markAnchor", str}},
        "Append a translated copy of a mark by matching named anchors. Preserves the base advance.");
    add("kern", {{"left", cp}, {"right", cp}, {"adjustment", integer(-32768, 32767)}},
        "Set the total horizontal adjustment, or zero to delete the pair.");
    add("direction", {{"codepoint", cp}}, "Normalize provably simple disjoint paths to clockwise exteriors by nesting.");
    add("mix", {{"codepoint", cp}, {"other", cp}, {"t", unit}},
        "Replace outline and width by interpolation toward other at t. Keep the target anchors.");
    add("boolean", {{"codepoint", cp}, {"other", cp},
        {"mode", Object{{"type", "string"}, {"enum", Array{"union", "subtract", "intersect", "xor"}}}}},
        "Combine filled outlines. Intersections can be approximate. Review at high magnification.");
    return sequence(Object{{"oneOf", std::move(options)}}, 1, 256);
}
} // namespace

void extend_catalogue(j::array &tools) {
    auto &build = tools.at(3).as_object().at("inputSchema").as_object();
    const auto cp = integer(32, 0x10ffff), rev = integer(1, 2147483647);
    const auto str = shape("string"), yes = shape("boolean");
    const Object text{{"type", "string"}, {"minLength", 1}, {"maxLength", 96}};
    const Object gap{{"type", "number"}, {"minimum", 0}, {"maximum", 16384}, {"multipleOf", 1.0 / 64}};
    const Object formats{{"type", "string"}, {"enum", Array{"all", "ttf", "source"}}};
    build.at("properties").as_object()["kerning"] = sequence(record({{"left", cp}, {"right", cp},
        {"adjustment", integer(-32768, 32767)}}, {"left", "right", "adjustment"}), 0, 4096);
    Object design = build;
    auto &properties = design.at("properties").as_object();
    properties.at("glyphs").as_object()["minItems"] = 0;
    properties["anchors"] = sequence(record({{"codepoint", cp}, {"name", str}, {"x", shape("number")}, {"y", shape("number")}},
        {"codepoint", "name", "x", "y"}), 0, 4096);
    const auto edits = operations(properties);
    const auto defs = design.at("$defs");
    const auto add = [&](const char *name, const char *description, Object schema, bool read = true) {
        const std::string_view method(name);
        if (method != "open_design" && method != "run_recipe" && method != "list_designs")
            schema.at("properties").as_object()["project"] = Object{{"type", "string"},
                {"description", "Handle from open_design or list_designs. Required for checked export, close and multiple projects."}};
        const bool replaces_state = !read && method != "open_design";
        tools.push_back(Object{{"name", name}, {"description", description}, {"inputSchema", std::move(schema)},
            {"annotations", Object{{"readOnlyHint", read}, {"openWorldHint", false}, {"destructiveHint", replaces_state}}}});
    };
    add("open_design", "Start a local design and retain its project handle. Use an empty glyphs array for a blank project. "
        "Export before disconnect. Coordinates in design units, y up, on the 1/64 grid.", design, false);
    add("read_design", "Read revision, pending proposal and history. Pass codepoints for paths, anchors and related pairs or full for the source.",
        record({{"proposal", str}, {"codepoints", sequence(cp, 1, 32)}, {"full", yes}}, {}));
    Object preview = record({{"revision", rev}, {"edits", edits}}, {"revision", "edits"});
    preview["$defs"] = defs;
    add("preview_edits", "Stage one atomic batch. Zero-based paths. Use snap:true on an edit to round to 1/64. "
        "Review the returned proposal with proof_text or audit_design. A valid new proposal supersedes the prior one.",
        std::move(preview), false);
    add("review_edits", "Compare the proposed metadata, glyphs, advances, anchors and kerning against the committed revision.",
        record({{"revision", rev}, {"proposal", str}}, {"revision", "proposal"}));
    add("discard_edits", "Discard only this pending proposal. Committed history and revision stay unchanged.",
        record({{"revision", rev}, {"proposal", str}}, {"revision", "proposal"}), false);
    add("commit_edits", "Commit exactly the reviewed proposal at its original revision, creating one undo step.",
        record({{"revision", rev}, {"proposal", str}}, {"revision", "proposal"}), false);
    add("undo_edit", "Restore the preceding committed snapshot. Revision increases.", record({{"revision", rev}}, {"revision"}), false);
    add("redo_edit", "Restore an undone snapshot. Revision increases.", record({{"revision", rev}}, {"revision"}), false);
    const auto slices = sequence(shape("number"), 1, 16);
    add("inspect_glyph", "Inspect nodes, joins, extrema, inflections, sidebearings and sampled ink spans [start,end,width].",
        record({{"proposal", str}, {"codepoint", cp}, {"rows", slices}, {"columns", slices}}, {"codepoint"}));
    add("audit_design", "Review flags for winding, topology, blank glyphs, vertical limits, overhangs and missing text.",
        record({{"proposal", str}, {"text", text}}, {}));
    add("check_masters", "Test two compatible drawings for continuous interpolation hazards before mix.",
        record({{"proposal", str}, {"first", cp}, {"second", cp}}, {"first", "second"}));
    auto spacing = record({{"proposal", str}, {"text", text}, {"target", gap}, {"minimum", gap},
        {"reference", Object{{"type", "string"}, {"minLength", 2}, {"maxLength", 2}}}, {"grid", yes}}, {"text", "minimum"});
    spacing["oneOf"] = Array{Object{{"required", Array{"target"}}}, Object{{"required", Array{"reference"}}}};
    add("space_text", "Fit pair adjustments against a target gap or reference pair. Enforce minimum horizontal "
        "separation on source and by default the reopened grid. Review suggestions with preview_edits.", std::move(spacing));
    Object sheet{{"text", text}, {"ppem", integer(12, 192)}, {"guides", yes}, {"grid", yes}};
    Object query = sheet;
    query["proposal"] = str;
    add("proof_text", "Render nominal LTR text in PNG and SVG with kerning, optionally from the reconstructed TTF curves.",
        record(std::move(query), {"text"}));
    add("preflight_export", "Prepare a revision or staged proposal without returning files. Choose ttf (default), source or all. "
        "Keep manifestSha256 for export_checked at manifest.revision after commit.",
        record({{"revision", rev}, {"proposal", str}, {"format", formats}}, {"revision"}));
    const Object hash{{"type", "string"}, {"pattern", "^[0-9a-f]{64}$"}};
    add("export_checked", "Export only if project, committed revision, format and every file match the preflight manifest. "
        "On mismatch read the current design and run preflight again.",
        record({{"revision", rev}, {"format", formats}, {"expectedManifestSha256", hash}},
               {"project", "revision", "format", "expectedManifestSha256"}));
    add("export_design", "Return committed files in memory. Source gives UFO 3 ZIP and JSON. Default all. "
        "Pin the preflight designSha256 with expectedDesignSha256 or the compiled sha256 with expectedSha256 (ttf or all).",
        record({{"revision", rev}, {"format", formats}, {"expectedSha256", hash}, {"expectedDesignSha256", hash}}, {"revision"}));
    add("list_designs", "Get open project handles, revisions and coverage.", record({}, {}));
    add("close_design", "Discard this in-memory design and history. Export first.",
        record({{"revision", rev}}, {"project", "revision"}), false);
    design.erase("$defs");
    auto recipe = record({{"design", std::move(design)}, {"edits", edits}, {"format", formats},
                          {"proof", record(std::move(sheet), {"text"})}}, {"design"});
    recipe["$defs"] = defs;
    add("run_recipe", "Run an isolated reproducible design, edit, export and optional proof job. Does not change the open design.",
        std::move(recipe));
}
} // namespace glyphometry::mcp
