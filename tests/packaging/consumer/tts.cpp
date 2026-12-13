#include <glyphometry/tts.hpp>
#include <stdexcept>

int main() {
    using namespace glyphometry::tts;
    const auto record = generate_recipient("temporary SDK check");
    const RecipientKey key(record.encrypted, "temporary SDK check");
    if (key.address() != record.address)
        return 1;
    try {
        (void)VerifiedDelivery::verify({}, {}, Receipt{});
    } catch (const std::invalid_argument &) {
        return 0;
    }
    return 1;
}
