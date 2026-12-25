#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry {

class FontFace;

// Name IDs of the OpenType name table.
enum class NameId : unsigned {
    copyright = 0,
    family = 1,
    subfamily = 2,
    unique_id = 3,
    full_name = 4,
    version = 5,
    postscript_name = 6,
    trademark = 7,
    manufacturer = 8,
    designer = 9,
    description = 10,
    vendor_url = 11,
    designer_url = 12,
    license = 13,
    license_url = 14,
    typographic_family = 16,
    typographic_subfamily = 17,
    sample_text = 19,
    variations_postscript_prefix = 25,
};

struct FontName {
    unsigned platform{}, encoding{}, language{}, name_id{};
    std::string language_tag; // BCP 47, such as "en" or "tr"; empty when unknown
    std::string text;         // UTF-8
};

// The strings of a font's name table, in table order. Unicode, Windows and
// Mac Roman strings are decoded. Records in other encodings and damaged
// strings are left out. A font without a name table has no names.
class FontNames {
  public:
    explicit FontNames(const FontFace &face);

    [[nodiscard]] const std::vector<FontName> &records() const noexcept { return records_; }

    // The name in the asked language ("tr", "de-CH"), else in English, else in
    // whatever language comes first. A language also matches its regions.
    [[nodiscard]] std::optional<std::string> find(unsigned name_id, std::string_view language = "en") const;
    [[nodiscard]] std::optional<std::string> find(NameId name, std::string_view language = "en") const {
        return find(static_cast<unsigned>(name), language);
    }

  private:
    std::vector<FontName> records_;
};

} // namespace glyphometry
