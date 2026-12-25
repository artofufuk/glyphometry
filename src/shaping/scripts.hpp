#pragma once

#include "unicode_data.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace glyphometry::layout {

using unicode::Tag;

// The script that an ISO 15924 code or an OpenType tag names, in any case.
Tag parse_script(std::string_view name);

// OpenType tags of a script in the order to look for them, newest first.
// The fallbacks for fonts that lack the script are among them.
std::vector<std::string> opentype_scripts(Tag script);

} // namespace glyphometry::layout
