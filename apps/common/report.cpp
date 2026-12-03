#include "report.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace glyphometry::cli {
namespace {
std::string text(const json::value &v) {
    const auto &s = v.as_string();
    return {s.data(), s.size()};
}

std::string escape(std::string_view s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        case '\'':
            out += "&#39;";
            break;
        default:
            out += c;
            break;
        }
    }
    return out;
}

boost::multiprecision::cpp_int digits(std::string_view s) {
    if (s.empty())
        throw std::invalid_argument("Missing coordinate digits");
    boost::multiprecision::cpp_int n = 0;
    for (char c : s) {
        if (c < '0' || c > '9')
            throw std::invalid_argument("Invalid coordinate");
        n = n * 10 + (c - '0');
    }
    return n;
}

Rational coordinate(const json::value &v) {
    if (v.is_int64())
        return Rational(v.as_int64());
    if (v.is_uint64())
        return Rational(v.as_uint64());
    if (v.is_string())
        return parse_rational(text(v));
    throw std::invalid_argument("Use an integer or exact coordinate string");
}

std::string join(const json::array &items) {
    std::string s;
    for (const auto &item : items) {
        if (!s.empty())
            s += ", ";
        s += item.is_string() ? escape(text(item)) : escape(json::serialize(item));
    }
    return s;
}

std::string glyph_cell(const json::value *value) {
    if (!value)
        return "None";
    const auto &o = value->as_object();
    return "<bdi>" + escape(text(o.at("name"))) + "</bdi> <small>GID " + json::serialize(o.at("gid")) +
           "</small>";
}

void entry(std::ostringstream &out, std::string_view kind, std::string_view label, const std::string &mapping,
           const json::value *a, const json::value *b, const std::string &detail = {}) {
    out << "<tbody data-kind=\"" << kind << "\"><tr><td>" << label << "</td><td>" << mapping << "</td><td>"
        << glyph_cell(a) << "</td><td>" << glyph_cell(b) << "</td></tr>";
    if (!detail.empty()) {
        out << "<tr><td colspan=\"4\"><details><summary>Evidence</summary>" << detail
            << "</details></td></tr>";
    }
    out << "</tbody>";
}

std::string file_info(const json::object &f) {
    return escape(text(f.at("name"))) + " (" + json::serialize(f.at("glyph_count")) +
           " glyphs)<details><summary>SHA-256</summary><code>" + escape(text(f.at("sha256"))) +
           "</code></details>";
}
}

Rational parse_rational(std::string_view token) {
    if (token.empty() || token.size() > 160)
        throw std::invalid_argument("Invalid coordinate length");
    const bool negative = token.front() == '-';
    if (negative || token.front() == '+')
        token.remove_prefix(1);
    const auto slash = token.find('/');
    const auto dot = token.find('.');
    Rational n;
    if (slash != token.npos) {
        auto den = digits(token.substr(slash + 1));
        if (den == 0)
            throw std::invalid_argument("Zero denominator");
        n = Rational(digits(token.substr(0, slash))) / den;
    } else if (dot != token.npos) {
        auto tail = token.substr(dot + 1);
        auto frac = digits(tail);
        boost::multiprecision::cpp_int den = 1;
        for (std::size_t i = 0; i < tail.size(); ++i)
            den *= 10;
        n = Rational(frac) / den;
        if (dot)
            n += digits(token.substr(0, dot));
    } else {
        n = digits(token);
    }
    if (boost::multiprecision::numerator(n) >> 256 || boost::multiprecision::denominator(n) >> 256) {
        throw Unsupported("Coordinate precision exceeds 256 bits");
    }
    return negative ? -n : n;
}

Outline read_outline(const fs::path &file) {
    return read_outline(file, nullptr);
}

Outline read_outline(const fs::path &file, std::string *source_sha256) {
    std::ifstream input(file, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open " + file.string());
    json::stream_parser parser;
    char buffer[8192];
    std::vector<std::uint8_t> source;
    std::size_t bytes = 0, nodes = 1;
    bool quoted = false, escaped = false;
    while (input.read(buffer, sizeof(buffer)) || input.gcount()) {
        const auto size = static_cast<std::size_t>(input.gcount());
        bytes += size;
        if (bytes > 4 * 1024 * 1024) throw Unsupported("Outline JSON byte budget");
        for (std::size_t i = 0; i < size; ++i) {
            char c = buffer[i];
            if (quoted) {
                if (escaped) escaped = false;
                else if (c == '\\') escaped = true;
                else if (c == '"') quoted = false;
            } else if (c == '"') quoted = true;
            else if (c == '{' || c == '[' || c == ',' || c == ':') ++nodes;
        }
        if (nodes > 450000) throw Unsupported("Outline JSON node budget");
        if (source_sha256) source.insert(source.end(), buffer, buffer + size);
        parser.write(buffer, size);
    }
    if (input.bad())
        throw std::runtime_error("Cannot read " + file.string());
    parser.finish();
    auto doc = parser.release();
    const auto &obj = doc.as_object();
    const auto &schema = obj.at("schema");
    if ((!schema.is_int64() && !schema.is_uint64()) || schema != 1) {
        throw std::invalid_argument("Expected outline schema 1");
    }
    if (const auto *fill = obj.if_contains("fill_rule"); fill && *fill != "nonzero") {
        throw Unsupported("Only nonzero fill is supported");
    }
    Outline outline;
    const auto &upem = obj.at("units_per_em");
    if (!upem.is_int64() && !upem.is_uint64())
        throw std::invalid_argument("Expected integer units per em");
    outline.units_per_em = upem.to_number<unsigned>();
    if (!outline.units_per_em)
        throw std::invalid_argument("Invalid units per em");
    if (const auto *frame = obj.if_contains("frame_id"))
        outline.frame = text(*frame);
    if (outline.frame.empty())
        throw std::invalid_argument("Empty frame identifier");
    for (const auto &contour : obj.at("contours").as_array()) {
        auto &dst = outline.contours.emplace_back();
        for (const auto &piece : contour.as_array()) {
            auto &seg = dst.emplace_back();
            const auto &pts = piece.as_array();
            if (pts.size() < 2 || pts.size() > 4)
                throw std::invalid_argument("Invalid segment degree");
            for (const auto &point : pts) {
                const auto &xy = point.as_array();
                if (xy.size() != 2)
                    throw std::invalid_argument("Expected two coordinates");
                seg.push_back({coordinate(xy[0]), coordinate(xy[1])});
            }
        }
        if (dst.empty())
            throw std::invalid_argument("Empty contour");
        for (std::size_t i = 0; i < dst.size(); ++i) {
            if (dst[i].back() != dst[(i + 1) % dst.size()].front())
                throw std::invalid_argument("Open or discontinuous contour");
        }
    }
    if (source_sha256) *source_sha256 = detail::sha256(source);
    return outline;
}

json::object decision_json(const Result &r) {
    json::object row{{"decision", r.decision}, {"method", r.method}};
    auto point = [](const Point &p) { return json::array{p.x.str(), p.y.str()}; };
    if (!r.reason.empty())
        row["reason"] = r.reason;
    if (r.witness)
        row["witness"] = point(*r.witness);
    if (r.winding)
        row["winding"] = json::array{(*r.winding)[0], (*r.winding)[1]};
    if (r.witness_cell) {
        json::array bounds;
        for (const auto &coordinate : *r.witness_cell)
            bounds.emplace_back(coordinate.str());
        row["witness_cell"] = std::move(bounds);
    }
    if (r.spatial_stats) {
        const auto &s = *r.spatial_stats;
        row["spatial_search"] = json::object{{"rows", s.spatial_rows}, {"cells", s.spatial_cells},
            {"max_depth_reached", s.spatial_depth}, {"hulls_at_depth_limit", s.spatial_depth_limited_hulls},
            {"winding_queries", s.spatial_queries}, {"work", s.spatial_work}, {"total_work", s.work}};
    }
    if (r.translation)
        row["translation"] = point(*r.translation);
    return row;
}

std::string svg_preview(const Outline &a, const Outline &b, const Result &r) {
    double xmin = std::numeric_limits<double>::infinity(), ymin = xmin;
    double xmax = -xmin, ymax = -xmin;
    std::size_t count = 0;
    std::vector<std::string> paths;
    for (auto outline : {&a, &b}) {
        std::ostringstream path;
        path.imbue(std::locale::classic());
        path << std::setprecision(10);
        auto point = [&](const Point &p) {
            double x = p.x.convert_to<double>(), y = p.y.convert_to<double>();
            xmin = std::min(xmin, x);
            ymin = std::min(ymin, y);
            xmax = std::max(xmax, x);
            ymax = std::max(ymax, y);
            path << ' ' << x << ' ' << y;
        };
        for (const auto &c : outline->contours) {
            if (c.empty())
                continue;
            path << 'M';
            point(c.front().front());
            for (const auto &s : c) {
                count += s.size();
                if (count > 4800)
                    return {};
                path << (s.size() == 2 ? 'L' : s.size() == 3 ? 'Q' : 'C');
                for (std::size_t i = 1; i < s.size(); ++i)
                    point(s[i]);
            }
            path << 'Z';
        }
        paths.push_back(path.str());
    }
    if (!count)
        return {};
    const double pad = std::max({xmax - xmin, ymax - ymin, 1.0}) * 0.06;
    if (!std::isfinite(pad))
        return {};
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(10) << "<div class=\"previews\">";
    for (std::size_t i = 0; i < 2; ++i) {
        const char *role = i ? "Candidate" : "Reference";
        out << "<figure><svg role=\"img\" aria-label=\"" << role << " glyph\" viewBox=\"" << xmin - pad << ' '
            << -ymax - pad << ' ' << xmax - xmin + 2 * pad << ' ' << ymax - ymin + 2 * pad
            << "\"><g transform=\"scale(1,-1)\"><path fill-rule=\"nonzero\" d=\"" << paths[i] << "\"/>";
        if (r.witness) {
            out << "<circle cx=\"" << r.witness->x.convert_to<double>() << "\" cy=\""
                << r.witness->y.convert_to<double>() << "\" r=\"" << pad * 0.17 << "\" fill=\"#dc6434\"/>";
        }
        out << "</g></svg><figcaption>" << role << "</figcaption></figure>";
    }
    return out.str() + "</div>";
}

std::string html_report(const Scan &scan) {
    const auto &r = scan.report;
    const auto &s = r.at("summary").as_object();
    std::ostringstream out;
    out << R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; base-uri 'none'; form-action 'none'">
<title>glyphometry glyph review</title><style>
:root{font:16px/1.5 system-ui,sans-serif;color:#172b26;background:#f7f8f4}main{max-width:1060px;margin:auto;padding:24px 16px}h1,h2,p{margin:.6em 0}h1{font-size:2.1rem}table{width:100%;border-collapse:collapse}td,th{text-align:left;vertical-align:top;padding:5px 8px}tbody{border-top:1px solid #c9d5cb}code,small{overflow-wrap:anywhere}small{display:block;color:#4a5d55}input,select{font:inherit;margin:4px;padding:6px}.tablewrap{overflow:auto}.previews{display:flex;gap:12px}figure{margin:0}svg{height:145px;max-width:190px;background:#e6ebe6;fill:#1c3127}details{margin-bottom:6px}[hidden]{display:none!important}summary{cursor:pointer}
</style></head><body><main><h1>glyphometry</h1><h2>Glyph fill review</h2>)HTML";
    out << "<div>Reference: " << file_info(r.at("left").as_object())
        << "</div><div>Candidate: " << file_info(r.at("right").as_object())
        << "</div><p>Status: " << escape(text(r.at("status")))
        << (r.at("complete").as_bool() ? " (complete)" : " (review incomplete)") << "</p><p>" << s.at("equal")
        << " equal, " << s.at("different") << " different, " << s.at("inconclusive")
        << " inconclusive. Unpaired: " << s.at("unpaired_left") << " reference, " << s.at("unpaired_right")
        << " candidate. Mappings: " << s.at("added_mappings") << " added, " << s.at("removed_mappings")
        << " removed.</p>";
    out << R"HTML(<div id="controls" hidden><label>Show <select id="mode"><option value="review">Needs review</option><option value="all">All entries</option><option value="different">Different</option><option value="inconclusive">Inconclusive</option><option value="equal">Equal</option><option value="unpaired">Unpaired</option><option value="added">Added mapping</option><option value="removed">Removed mapping</option></select></label>
<label>Find <input id="query" type="search" placeholder="Glyph name or U+20BA"></label><output id="count"></output></div>
<div class="tablewrap"><table><thead><tr><th>Result</th><th>Unicode mapping</th><th>Reference glyph</th><th>Candidate glyph</th></tr></thead>)HTML";
    std::size_t i = 0;
    for (const auto &v : r.at("pairs").as_array()) {
        const auto &p = v.as_object();
        auto kind = text(p.at("decision"));
        std::string detail = "<p>" + escape(text(p.at("method"))) + "</p><p>Matched by " +
                             join(p.at("match").as_array()) + "</p>";
        if (auto why = p.if_contains("reason"))
            detail += "<p>" + escape(text(*why)) + "</p>";
        for (auto key : {"translation", "witness", "winding"}) {
            if (auto field = p.if_contains(key))
                detail += "<p>" + std::string(key) + ": " + join(field->as_array()) + "</p>";
        }
        if (auto found = scan.previews.find(i); found != scan.previews.end())
            detail += found->second;
        entry(out, kind, kind, join(p.at("mappings").as_array()), &p.at("left"), &p.at("right"), detail);
        ++i;
    }
    for (const auto &v : r.at("mapping_changes").as_array()) {
        const auto &e = v.as_object();
        const bool added = e.at("side") == "right";
        entry(out, added ? "added" : "removed", added ? "Added mapping" : "Removed mapping",
              escape(text(e.at("mapping"))), added ? nullptr : &e.at("glyph"),
              added ? &e.at("glyph") : nullptr);
    }
    const auto &unpaired = r.at("unpaired").as_object();
    for (auto side : {"left", "right"}) {
        const bool left = std::string_view(side) == "left";
        for (const auto &glyph : unpaired.at(side).as_array()) {
            entry(out, "unpaired", "Unpaired glyph", "", left ? &glyph : nullptr, left ? nullptr : &glyph);
        }
    }
    out << R"HTML(</table></div></main><script>
const controls=document.getElementById('controls'),mode=document.getElementById('mode'),q=document.getElementById('query'),count=document.getElementById('count');
const rows=Array.from(document.querySelectorAll('tbody[data-kind]'),el=>({el,kind:el.dataset.kind,content:el.textContent.toLowerCase()}));
if(rows.every(x=>x.kind==='equal'))mode.value='all';
function update(){let n=0;const what=mode.value,query=q.value.trim().toLowerCase();for(const r of rows){const pass=(what==='all'||what===r.kind||(what==='review'&&r.kind!=='equal'))&&r.content.includes(query);r.el.hidden=!pass;if(pass)n++;}count.textContent=n+' of '+rows.length+' entries';}
controls.hidden=false;mode.addEventListener('change',update);q.addEventListener('input',update);update();
</script></body></html>)HTML";
    return out.str();
}
}
