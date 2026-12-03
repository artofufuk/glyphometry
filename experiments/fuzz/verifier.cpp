#include "verify_limits.hpp"
#include <cstdint>

// The first line is the trusted selection document, the remainder is evidence.
// A mutated first line therefore exercises the same parser boundary as a CLI caller.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size > 16384) return 0;
    std::string_view packet(reinterpret_cast<const char*>(data), size);
    const auto split = packet.find('\n');
    (void)glyphometry::verification::verify_serialized(packet.substr(0, split),
        split == packet.npos ? std::string_view{} : packet.substr(split + 1), smoke_verify_limits());
    return 0;
}
