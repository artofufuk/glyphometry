#include "cff.hpp"
#include <glyphometry/font.hpp>
#include <iostream>
#include <string_view>

using glyphometry::Point;
using glyphometry::detail::Cff;
using Buffer = std::vector<std::uint8_t>;

namespace {
void check(bool ok, std::string_view message) {
    if (!ok) throw std::runtime_error(std::string(message));
}

void append(Buffer& a, const Buffer& b) { a.insert(a.end(), b.begin(), b.end()); }

Buffer index(std::vector<Buffer> items) {
    Buffer data{0, static_cast<std::uint8_t>(items.size())};
    if (items.empty()) return data;
    data.push_back(2);
    unsigned offset = 1;
    for (std::size_t i = 0; i <= items.size(); ++i) {
        data.push_back(static_cast<std::uint8_t>(offset >> 8));
        data.push_back(static_cast<std::uint8_t>(offset));
        if (i < items.size()) offset += static_cast<unsigned>(items[i].size());
    }
    for (const auto& item : items) append(data, item);
    return data;
}

void dict_integer(Buffer& b, unsigned n) {
    b.push_back(29);
    for (int shift = 24; shift >= 0; shift -= 8) b.push_back(static_cast<std::uint8_t>(n >> shift));
}

Buffer top_dict(unsigned chars, unsigned charset, unsigned priv, const Buffer& extras) {
    Buffer top;
    dict_integer(top,chars); top.push_back(17);
    dict_integer(top,charset); top.push_back(15);
    top.push_back(141); dict_integer(top,priv); top.push_back(18);
    append(top,extras);
    return index({top});
}

Buffer table(Buffer glyph, Buffer extra_dict = {}, Buffer subrs = {159,139,5,11}) {
    Buffer prefix{1,0,4,4};
    append(prefix,index({{'T','e','s','t'}}));
    Buffer strings = index({{'m','a','r','k'}});
    // Global subroutine 0 draws a curve and returns; local subroutine 0 draws a line.
    Buffer global = index({{142,143,144,145,146,139,8,11}});
    Buffer chars = index({{14},std::move(glyph)});
    Buffer charset{0,1,135}; // format 0, SID 391
    unsigned chars_off = static_cast<unsigned>(prefix.size() + top_dict(0,0,0,extra_dict).size() +
                                               strings.size() + global.size());
    unsigned set_off = chars_off + static_cast<unsigned>(chars.size());
    append(prefix,top_dict(chars_off, set_off,set_off+static_cast<unsigned>(charset.size()),extra_dict));
    append(prefix,strings); append(prefix,global); append(prefix,chars); append(prefix,charset);
    append(prefix,{141,19}); // Subrs INDEX follows the two-byte Private DICT.
    append(prefix,index({subrs}));
    return prefix;
}

void subroutines_and_masks() {
    Cff face(table({159,149,149,1,19,0x80,149,154,21,32,10,32,29,14}),1000,2);
    check(face.names() == std::vector<std::string>{".notdef","mark"}, "name-keyed charset");
    check(face.outline(0).contours.empty(), "empty endchar");
    auto path=face.outline(1);
    check(path.units_per_em == 1000 && path.contours.size() == 1, "outline header");
    const auto& c=path.contours[0];
    check(c.size()==3, "line, cubic and closing line");
    check(c[0]==glyphometry::Segment{{10,15},{30,15}}, "local subroutine line");
    check(c[1]==glyphometry::Segment{{30,15},{33,19},{38,25},{45,25}}, "global subroutine curve");
    check(c[2].back()==Point{10,15}, "closed contour");
}

void flex_and_alternating_curves() {
    Buffer program{139,139,21};
    for (int n : {1,2,3,4,5,6,7,8,9}) program.push_back(static_cast<std::uint8_t>(139+n));
    append(program,{12,36});
    for (int n : {1,2,3,4,5,6,7,8,9}) program.push_back(static_cast<std::uint8_t>(139+n));
    append(program,{31,14});
    auto path=Cff(table(program),1000,2).outline(1);
    const auto& c=path.contours[0];
    check(c.size()==5 && c[1].back()==Point{31,0}, "hflex1 endpoint");
    check(c[2]==glyphometry::Segment{{31,0},{32,0},{34,3},{34,7}}, "hvcurveto horizontal-first");
    check(c[3]==glyphometry::Segment{{34,7},{34,12},{40,19},{48,28}}, "hvcurveto optional last dy");
}

void fixed_coordinates_and_contours() {
    // x = -1.5 in signed 16.16, y = 4.
    Buffer program{255,0xff,0xfe,0x80,0,143,21,149,6,139,149,21,141,6,14};
    auto path=Cff(table(program),1000,2).outline(1);
    glyphometry::Rational half= glyphometry::Rational(1)/2;
    check(path.contours.size()==2, "two contours");
    check(path.contours[0][0].front()==Point{-3*half,4}, "signed fixed-point");
    check(path.contours[1][0].front()==Point{17*half,14}, "next moveto is relative to previous endpoint");
}

template<class E, class Function>
void expect(Function f, std::string_view message) {
    try { f(); } catch (const E&) { return; }
    throw std::runtime_error(std::string(message));
}

void failure_cases() {
    expect<glyphometry::Unsupported>([]{Cff face(table({14},{139,139,139,12,30}),1000,2);}, "CID rejected");
    expect<glyphometry::Unsupported>([]{Cff face(table({14}),2048,2);}, "unmatched matrix rejected");
    expect<glyphometry::Unsupported>([]{Cff(table({139,139,139,139,14}),1000,2).outline(1);}, "legacy composite rejected");
    expect<std::runtime_error>([]{Cff(table({139,139,21,149,5,14}),1000,2).outline(1);}, "incomplete line rejected");
    expect<std::runtime_error>([]{Cff(table({149,149,1,19}),1000,2).outline(1);}, "truncated mask rejected");
    expect<glyphometry::Unsupported>([]{Cff(table({32,10,14},{},{32,10,11}),1000,2).outline(1);}, "subroutine recursion stopped");
}
}

int main() {
    try {
        subroutines_and_masks();
        flex_and_alternating_curves();
        fixed_coordinates_and_contours();
        failure_cases();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
