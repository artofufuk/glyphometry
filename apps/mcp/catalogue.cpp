#include "design.hpp"
#include "sha256.hpp"

namespace glyphometry::mcp {
namespace {
namespace j = boost::json;

j::object tool(const char *name, const char *description, const char *schema) {
    return {{"name", name}, {"description", description}, {"inputSchema", j::parse(schema)},
            {"annotations", {{"readOnlyHint", true}, {"openWorldHint", false}}}};
}

// Embedded resources use the standard, padded alphabet.
std::string encode(std::span<const std::uint8_t> bytes) {
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    output.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned a = bytes[i];
        const unsigned b = i + 1 < bytes.size() ? bytes[i + 1] : 0;
        const unsigned c = i + 2 < bytes.size() ? bytes[i + 2] : 0;
        output.push_back(alphabet[a >> 2]);
        output.push_back(alphabet[((a & 3) << 4) | (b >> 4)]);
        output.push_back(i + 1 < bytes.size() ? alphabet[((b & 15) << 2) | (c >> 6)] : '=');
        output.push_back(i + 2 < bytes.size() ? alphabet[c & 63] : '=');
    }
    return output;
}
} // namespace

j::array catalogue() {
    j::array tools{
        tool("list_fonts", "List registered font aliases, snapshot digests, metrics and variation axes.",
             R"({"type":"object","properties":{},"additionalProperties":false})"),
        tool("document_font", "Measure unhinted outlines in design units. Returns exact winding moments, "
             "bounds, missing mappings and a Markdown report. Coordinates are user axis values.",
             R"({
                "type":"object","additionalProperties":false,"required":["font","codepoints"],
                "properties":{
                  "font":{"type":"string"},
                  "codepoints":{"type":"array","minItems":1,"maxItems":64,
                     "items":{"type":"integer","minimum":0,"maximum":1114111}},
                  "location":{"type":"object","additionalProperties":{"type":"number","multipleOf":0.0000152587890625}}
                }
             })"),
        tool("check_join", "Can the seam before this zero-based segment be removed by a single exact "
             "subdivision parameter across a variable font? Omitted axes span their full user range.",
             R"({
                "type":"object","additionalProperties":false,"required":["font","codepoint","contour","seam"],
                "properties":{
                  "font":{"type":"string"},
                  "codepoint":{"type":"integer","minimum":0,"maximum":1114111},
                  "contour":{"type":"integer","minimum":0,"maximum":65535},
                  "seam":{"type":"integer","minimum":0,"maximum":65535},
                  "ranges":{"type":"object","additionalProperties":{"type":"array","minItems":2,"maxItems":2,
                    "items":{"type":"number","multipleOf":0.0000152587890625}}}
                }
             })"),
        tool("build_font", "Compile original drawings into a static Regular TTF and a Markdown report. "
             "Each contour begins with [x,y]. Append [x,y] for line, [cx,cy,x,y] for quadratic or "
             "[c1x,c1y,c2x,c2y,x,y] for cubic. Paths close by line. Use y up, clockwise exteriors and "
             "counterclockwise holes. Empty contours array for spaces. Alternatively send a drawing with "
             "closed paths and absolute handles in page points. At most 4096 segments in all.",
             R"({
                "type":"object","additionalProperties":false,
                "$defs":{"pair":{"type":"array","minItems":2,"maxItems":2,
                  "items":{"type":"number","minimum":-1000000,"maximum":1000000}}},
                "required":["family","postscriptName","unitsPerEm","ascent","descent","tolerance","glyphs"],
                "properties":{
                  "family":{"type":"string","minLength":1,"maxLength":120,"description":"UTF-8, at most 120 bytes"},
                  "postscriptName":{"type":"string","pattern":"^[A-Za-z0-9-]{1,63}$"},
                  "unitsPerEm":{"type":"integer","minimum":16,"maximum":16384},
                  "ascent":{"type":"integer","minimum":1,"maximum":32767},
                  "descent":{"type":"integer","minimum":-32768,"maximum":0},
                  "tolerance":{"type":"number","minimum":0,"maximum":16384,"multipleOf":0.015625,
                    "description":"Maximum corresponding-point distance in design units, at most one em"},
                  "glyphs":{"type":"array","minItems":1,"maxItems":256,"items":{
                    "type":"object","additionalProperties":false,"required":["codepoint","advance"],
                    "oneOf":[{"required":["contours"]},{"required":["drawing"]}],
                    "properties":{
                      "codepoint":{"type":"integer","minimum":32,"maximum":1114111},
                      "advance":{"type":"integer","minimum":0,"maximum":65535},
                      "drawing":{"type":"object","additionalProperties":false,
                        "required":["origin","unitsPerPoint","yDown","paths"],
                        "properties":{
                          "origin":{"$ref":"#/$defs/pair"},
                          "unitsPerPoint":{"type":"number","exclusiveMinimum":0,"maximum":16384,"multipleOf":0.0000152587890625},
                          "yDown":{"type":"boolean"},
                          "paths":{"type":"array","minItems":1,"maxItems":64,"items":{
                            "type":"object","additionalProperties":false,"required":["closed","pathPoints"],
                            "properties":{
                              "closed":{"const":true},"reverse":{"type":"boolean"},
                              "pathPoints":{"type":"array","minItems":2,"maxItems":4096,"items":{
                                "type":"object","additionalProperties":false,"required":["anchor","leftDirection","rightDirection"],
                                "properties":{
                                  "anchor":{"$ref":"#/$defs/pair"},
                                  "leftDirection":{"$ref":"#/$defs/pair"},
                                  "rightDirection":{"$ref":"#/$defs/pair"}
                                }
                              }}
                            }
                          }}
                        }
                      },
                      "contours":{"type":"array","maxItems":64,"items":{
                        "type":"array","minItems":2,"maxItems":4097,"items":{
                          "type":"array","minItems":2,"maxItems":6,
                          "items":{"type":"number","minimum":-32768,"maximum":32767,"multipleOf":0.015625}
                        }
                      }}
                    }
                  }}
                }
             })")
    };
    extend_catalogue(tools);
    return tools;
}

j::object result(const Report &report) {
    const auto uri = [](const auto &bytes, const char *name) {
        const auto hash = detail::sha256({reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
        return "glyphometry://sha256/" + hash + "/" + name;
    };
    j::array content{j::object{{"type", "text"}, {"text", j::serialize(report.fields)}}};
    if (!report.markdown.empty())
        content.push_back(j::object{{"type", "resource"}, {"resource", {{"uri", uri(report.markdown, "report.md")},
            {"mimeType", "text/markdown"}, {"text", report.markdown}}}});
    if (!report.ttf.empty())
        content.push_back(j::object{{"type", "resource"}, {"resource", {{"uri", uri(report.ttf, "font.ttf")},
            {"mimeType", "font/ttf"}, {"blob", encode(report.ttf)}}}});
    if (!report.ufo.empty()) {
        content.push_back(j::object{{"type", "resource"}, {"resource", {{"uri", uri(report.ufo, "source.ufoz")},
            {"mimeType", "application/zip"}, {"blob", encode(report.ufo)}}}});
        content.push_back(j::object{{"type", "resource"}, {"resource", {{"uri", uri(report.project, "project.json")},
            {"mimeType", "application/json"}, {"text", report.project}}}});
    }
    if (!report.png.empty())
        content.push_back(j::object{{"type", "image"}, {"mimeType", "image/png"}, {"data", encode(report.png)}});
    if (!report.svg.empty()) {
        content.push_back(j::object{{"type", "resource"}, {"resource", {{"uri", uri(report.svg, "proof.svg")},
            {"mimeType", "image/svg+xml"}, {"text", report.svg}}}});
    }
    return {{"content", std::move(content)}, {"structuredContent", report.fields}, {"isError", false}};
}
} // namespace glyphometry::mcp
