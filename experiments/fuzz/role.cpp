#include "manifest.hpp"
#include "component_manifest.hpp"
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size > 16384) return 0;
    using namespace glyphometry::profile::manifest_io;
    const std::string_view bytes(reinterpret_cast<const char*>(data), size);
    try {
        auto entry = parse(bytes);
        (void)select_role(entry, 152, 4, "body");
        (void)select_role(entry, 152, 4, "both_dots");
    } catch (const std::exception&) { /* malformed JSON or an unsupported role partition */ }
    try { (void)glyphometry::cli::parse_component_manifest(bytes); }
    catch (const std::exception&) { /* invalid two-font manifest */ }
    return 0;
}
