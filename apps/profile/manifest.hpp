#pragma once

#include <boost/json.hpp>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>

namespace glyphometry::profile::manifest_io {
inline boost::json::object parse(std::string_view bytes) {
    if (bytes.size() > 1024 * 1024) throw std::invalid_argument("Manifest byte limit");
    return boost::json::parse(bytes).as_object();
}
template<class T> T natural(const boost::json::value& value) {
    if (!value.is_uint64() && !(value.is_int64() && value.as_int64() >= 0))
        throw std::invalid_argument("Expected a nonnegative integer");
    return value.to_number<T>();
}
inline std::optional<std::set<std::size_t>> select_role(const boost::json::object& entry,
    unsigned expected_gid, std::size_t count, std::string_view part) {
    if (natural<unsigned>(entry.at("gid")) != expected_gid)
        throw std::invalid_argument("Role GID mismatch");
    const auto& groups = entry.at("parts").as_object();
    if (groups.contains("both_dots") || groups.contains("whole"))
        throw std::invalid_argument("Reserved derived role");
    if (!groups.if_contains(part) && part != "both_dots") return {};
    if (part == "both_dots" && (!groups.if_contains("left_dot") || !groups.if_contains("right_dot")))
        return {};
    std::set<std::size_t> seen, selected;
    for (const auto& [role, value] : groups) {
        if (value.as_array().empty()) throw std::invalid_argument("Empty role");
        for (const auto& index : value.as_array()) {
            const auto n = natural<std::size_t>(index);
            if (n >= count || !seen.insert(n).second) throw std::invalid_argument("Invalid role partition");
            if (role == part || (part == "both_dots" && (role == "left_dot" || role == "right_dot")))
                selected.insert(n);
        }
    }
    if (seen.size() != count) throw std::invalid_argument("Incomplete role partition");
    return selected;
}
}
