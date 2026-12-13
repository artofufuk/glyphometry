#pragma once
#include "design.hpp"
#include <glyphometry/ownership.hpp>

namespace glyphometry::mcp {
std::string hex_key(const tyq::PublicKey &key);
tyq::VerifiedFont open_tyq(const std::filesystem::path &path, std::string_view trust);
j::object describe(const tyq::VerifiedFont &font);
Report instantiate(const tyq::VerifiedFont &font, std::uint32_t ppem64);
inline ownership::View bytes_of(std::string_view data) {
    return {reinterpret_cast<const std::uint8_t *>(data.data()), data.size()};
}
j::object verify_owner(ownership::View font, std::string_view trust, ownership::View detached = {});

class ProofOnly {
public:
    ProofOnly(const std::filesystem::path &path, std::string_view trust, std::string_view text);
    static j::array tools();
    Report call(std::string_view name, const j::object &args) const;
private:
    j::object claim_;
    tyq::Bytes png_;
};

class Publications {
public:
    bool empty() const { return fonts_.empty(); }
    void bind(std::string_view binding, std::string_view trust);
    void advertise(j::array &tools) const;
    std::optional<Report> call(std::string_view name, const j::object &args) const;
private:
    std::map<std::string, tyq::VerifiedFont> fonts_;
};
} // namespace glyphometry::mcp
