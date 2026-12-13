#pragma once
#include "design.hpp"
#include <glyphometry/tyq.hpp>

namespace glyphometry::mcp {
std::string read_bytes(const std::filesystem::path &path, std::size_t limit);
std::string hex_key(const tyq::PublicKey &key);
tyq::VerifiedFont open_tyq(const std::filesystem::path &path, std::string_view trust);
j::object describe(const tyq::VerifiedFont &font);
Report instantiate(const tyq::VerifiedFont &font, std::uint32_t ppem64);

class Publications {
public:
    void bind(std::string_view binding, std::string_view trust);
    void advertise(j::array &tools) const;
    std::optional<Report> call(std::string_view name, const j::object &args) const;
private:
    std::map<std::string, tyq::VerifiedFont> fonts_;
};
} // namespace glyphometry::mcp
