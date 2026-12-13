#pragma once

#include <array>
#include <string_view>

namespace glyphometry::tyq {
enum class KeyRole { publisher, recipient, authority };

class Password {
public:
    Password() = default;
    Password(const Password &) = delete;
    Password &operator=(const Password &) = delete;
    ~Password();
    std::string_view read(bool from_pipe, bool confirm, KeyRole role = KeyRole::publisher);

private:
    std::array<char, 1026> buffer_{};
    std::string_view line(bool interactive);
};
} // namespace glyphometry::tyq
