#include <glyphometry/tyq.hpp>
#include <stdexcept>

int main() {
    const auto key = glyphometry::tyq::parse_address(
        "tyq16adfsqvzky9t042tlmfujeq88g8wzuhnm2nzxfd0qgdx3ac82ydqgf5tse");
    try {
        (void)glyphometry::tyq::VerifiedFont::open({}, key);
    } catch (const std::invalid_argument &) {
        return 0;
    }
    return 1;
}
