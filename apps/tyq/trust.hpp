#pragma once
#include "input.hpp"
#include <glyphometry/approval.hpp>
#include <stdexcept>

namespace glyphometry::tyq {
// The directory is local operator state, never a path supplied by a tool
// call. Each immutable generation gets its own exclusive publication name.
struct LocalHistory {
    std::string checkpoint;
    std::uint64_t generation;
};

inline LocalHistory read_history(const std::filesystem::path &dir, std::string_view minimum = {}) {
    namespace fs = std::filesystem;
    if (!fs::is_directory(fs::symlink_status(dir)) || !fs::is_regular_file(fs::symlink_status(dir / "root.gmac")))
        throw std::invalid_argument("Expected a local approval store");
    const auto genesis = read_bytes(dir / "root.gmac", 216);
    std::size_t count = 0;
    for (const auto &entry : fs::directory_iterator(dir)) {
        if (entry.path().extension() == ".gmah") {
            if (!fs::is_regular_file(entry.symlink_status()) || ++count > 65535)
                throw std::invalid_argument("Invalid approval history entry or store capacity exceeded");
        }
    }
    Bytes headers;
    headers.reserve(count * approval::header_size);
    for (std::size_t i = 2; i <= count + 1; ++i) {
        const auto path = dir / (std::to_string(i) + ".gmah");
        const auto data = read_bytes(path, approval::header_size);
        if (data.size() != approval::header_size)
            throw std::invalid_argument("Incomplete approval history entry");
        headers.insert(headers.end(), data.begin(), data.end());
    }
    return {approval::replay(genesis, headers, minimum), count + 1};
}

inline std::string checkpoint(std::string_view source) {
    if (source.starts_with("guard:")) {
        source.remove_prefix(6);
        const auto split = source.find(':');
        if (!split || split == source.npos || split+1 == source.size())
            throw std::invalid_argument("Expected guard:CHECKPOINT:DIRECTORY");
        return read_history(std::string(source.substr(split+1)), source.substr(0, split)).checkpoint;
    }
    if (source.starts_with("store:"))
        return read_history(std::string(source.substr(6))).checkpoint;
    return std::string(source);
}

inline approval::Validity validity(std::string_view source) {
    return source.starts_with("guard:") ? approval::Validity::require_expiry : approval::Validity::until_replaced;
}

inline void check_current(std::string_view source, std::string_view expected) {
    if (checkpoint(source) != expected)
        throw std::invalid_argument("Approval changed. Obtain the current proof.");
}
} // namespace glyphometry::tyq
