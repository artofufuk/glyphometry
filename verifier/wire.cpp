#include "internal.hpp"
#include <algorithm>
#include <limits>

namespace glyphometry::verification::internal {

void need(bool ok, const char* message) {
    if (!ok) throw std::invalid_argument(message);
}
void Budget::poll() const {
    need(!limits.cancel.stop_requested(), "cancelled");
    need(std::chrono::steady_clock::now() - start < limits.wall_time, "verification time budget");
}
void Budget::visit() {
    poll();
    need(++visits <= limits.winding_visits, "winding visit budget");
}
const json::object& object(const json::value& v, std::initializer_list<const char*> keys) {
    const auto& obj = v.as_object();
    need(obj.size() == keys.size(), "wrong object fields");
    for (const auto key : keys) need(obj.contains(key), "missing object field");
    return obj;
}
const json::array& array(const json::value& v, std::size_t size) {
    const auto& a = v.as_array();
    need(a.size() == size, "wrong array length");
    return a;
}
std::size_t index(const json::value& v, std::size_t maximum) {
    const auto n = v.to_number<std::uint64_t>();
    need((v.is_int64() || v.is_uint64()) && n <= maximum, "out of range index");
    return static_cast<std::size_t>(n);
}
std::string string(const json::value& v) {
    const auto& s = v.as_string();
    need(!s.empty() && s.size() <= 1024, "string field size");
    return std::string(s);
}
Rational rational(const json::value& v, Budget& budget) {
    const auto& s = v.as_string();
    auto bits = std::min(budget.limits.input_bits, 256u);
    need(!s.empty() && s.size() <= 2 * (bits / 3 + 2) + 2, "rational text budget");
    const std::string_view token(s.data(),s.size());
    const auto slash = token.find('/');
    auto integer = [&](std::string_view part, bool signed_numerator) {
        if (signed_numerator && part.starts_with('-')) part.remove_prefix(1);
        need(!part.empty() && part.size() <= bits / 3 + 2, "integer text budget");
        need(part == "0" || part.front() != '0', "noncanonical leading zero");
        need(std::all_of(part.begin(), part.end(), [](char ch){ return ch >= '0' && ch <= '9'; }),
             "invalid integer digits");
    };
    integer(token.substr(0,slash), true);
    if (slash != token.npos) {
        auto den = token.substr(slash + 1);
        integer(den, false);
        need(den != "0", "zero denominator");
    }
    Rational q{std::string(token)};
    auto fits = [&](boost::multiprecision::cpp_int n) {
        if (n < 0) n = -n;
        return n == 0 || boost::multiprecision::msb(n) < bits;
    };
    need(fits(numerator(q)) && fits(denominator(q)) && q.str() == token, "noncanonical or oversized rational");
    return q;
}
json::value point_value(const Point& p) { return json::array{p.x.str(), p.y.str()}; }
Point point(const json::value& v, Budget& budget) {
    const auto& a = array(v, 2);
    return {rational(a[0], budget), rational(a[1], budget)};
}

json::value parse(std::string_view source, Budget& budget) {
    need(source.size() <= std::min<std::size_t>(budget.limits.bytes_per_document, 8 * 1024 * 1024),
         "document byte budget");
    budget.poll();
    std::string compact;
    compact.reserve(source.size());
    bool quoted = false, escaped = false;
    std::size_t tokens = 1;
    for (char ch : source) {
        if (!quoted && (ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t')) continue;
        compact.push_back(ch);
        if (quoted) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') quoted = false;
        } else if (ch == '"') quoted = true;
        else if (ch == '{' || ch == '[' || ch == ',' || ch == ':') ++tokens;
    }
    need(tokens <= budget.limits.json_nodes, "JSON node budget");
    json::parse_options opts;
    opts.max_depth = 24;
    auto result = json::parse(source, {}, opts);
    // Duplicate names disappear during JSON DOM parsing. Round tripping the
    // compact spelling rejects them, non-integer numeric forms and alternate
    // string escapes. Ordinary whitespace outside strings is allowed.
    need(json::serialize(result) == compact, "noncanonical JSON token or duplicate field");
    budget.poll();
    return result;
}
}
