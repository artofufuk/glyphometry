// Feeds arbitrary frames to the MCP server and its design tools.
#include "design.hpp"
#include "transport.hpp"

#include <cstdint>
#include <sstream>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) {
    using namespace glyphometry::mcp;
    if (size > 16384)
        return 0;
    static const auto tools = catalogue();
    const Fonts fonts;
    Studio studio(fonts);
    std::istringstream input(std::string(reinterpret_cast<const char *>(data), size));
    std::ostringstream output;
    (void)serve(input, output, tools, [&](std::string_view name, const boost::json::object &args, std::stop_token stop) {
        return result(studio.call(name, args, stop));
    });
    return 0;
}
