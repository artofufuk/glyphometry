#pragma once

#include <boost/json.hpp>
#include <functional>
#include <iosfwd>
#include <stop_token>
#include <string_view>

namespace glyphometry::mcp {
// Returns an MCP tool result with content and optional structuredContent.
// Throw std::invalid_argument for bad tool arguments, std::runtime_error for execution failures.
using Handler = std::function<boost::json::object(std::string_view, const boost::json::object &, std::stop_token)>;
[[nodiscard]] boost::json::object describe_server(boost::json::array tools, bool include_prompts = true);
int serve(std::istream &input, std::ostream &output, const boost::json::array &tools, const Handler &call, bool include_prompts = true);
}
