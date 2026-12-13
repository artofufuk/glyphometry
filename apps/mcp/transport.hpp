#pragma once

#include <boost/json.hpp>
#include <functional>
#include <iosfwd>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>

namespace glyphometry::mcp {
// Returns an MCP tool result with content and optional structuredContent.
// Throw std::invalid_argument for bad tool arguments, std::runtime_error for execution failures.
using Handler = std::function<boost::json::object(std::string_view, const boost::json::object &, std::stop_token)>;
class WorkflowError : public std::invalid_argument {
public:
    WorkflowError(const char *code, const std::string &message) : std::invalid_argument(message), code(code) {}
    const std::string code;
};
enum class Profile { studio, checked, publications, proof_only, approved_preview };
[[nodiscard]] boost::json::object describe_server(boost::json::array tools, Profile profile = Profile::studio);
int serve(std::istream &input, std::ostream &output, const boost::json::array &tools, const Handler &call,
          Profile profile = Profile::studio);
}
