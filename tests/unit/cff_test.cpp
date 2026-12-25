#include "cff.hpp"
#include <glyphometry/font.hpp>
#include <array>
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

// Three glyphs of a CID-keyed font. The second and third call local
// subroutine 0 of different Font DICTs.
Buffer cid_table(const Buffer& select, const Buffer& matrix = {}) {
    Buffer prefix{1,0,4,4};
    append(prefix, index({{'C','I','D'}}));
    const auto chars = index({{14}, {149,139,21,32,10,14}, {149,139,21,32,10,14}});
    const auto top = [&](unsigned chars_at, unsigned select_at, unsigned array_at) {
        Buffer dict{139,139,139,12,30};
        append(dict, matrix);
        dict_integer(dict, chars_at); dict.push_back(17);
        dict_integer(dict, select_at); append(dict, {12,37});
        dict_integer(dict, array_at); append(dict, {12,36});
        return index({dict});
    };
    const auto chars_at = static_cast<unsigned>(prefix.size() + top(0,0,0).size() + 2 + 2);
    const auto select_at = static_cast<unsigned>(chars_at + chars.size());
    const auto private_at = static_cast<unsigned>(select_at + select.size());
    // Each Private DICT is two bytes and its Subrs INDEX follows.
    Buffer privates{141,19};
    append(privates, index({{159,139,5,11}}));
    const auto second = static_cast<unsigned>(private_at + privates.size());
    append(privates, {141,19});
    append(privates, index({{139,159,5,11}}));
    const auto font_dict = [](unsigned at) {
        Buffer dict{141};
        dict_integer(dict, at); dict.push_back(18);
        return dict;
    };
    append(prefix, top(chars_at, select_at, static_cast<unsigned>(private_at + privates.size())));
    append(prefix, {0,0,0,0}); // empty String and Global Subr INDEX
    append(prefix, chars); append(prefix, select); append(prefix, privates);
    append(prefix, index({font_dict(private_at), font_dict(second)}));
    return prefix;
}

void cid_keyed() {
    for (const auto& select : {Buffer{0,0,0,1}, Buffer{3,0,2,0,0,0,0,2,1,0,3},
                               Buffer{4,0,0,0,2,0,0,0,0,0,0,0,0,0,2,0,1,0,0,0,3}}) {
        const Cff face(cid_table(select), 1000, 3);
        check(!face.has_stored_names() && face.outline(0).contours.empty(), "CID-keyed font");
        check(face.outline(1).contours[0][0] == glyphometry::Segment{{10,0},{30,0}}, "first Font DICT");
        check(face.outline(2).contours[0][0] == glyphometry::Segment{{10,0},{10,20}}, "second Font DICT");
    }
    for (const auto& select : {Buffer{0,0,0,2}, Buffer{3,0,1,0,1,0,0,3}, Buffer{3,0,2,0,0,0,0,0,1,0,3}, Buffer{9,0,0,0}}) {
        bool rejected = false;
        try { (void)Cff(cid_table(select), 1000, 3); } catch (const std::runtime_error&) { rejected = true; }
        check(rejected, "FDSelect outside the font");
    }
}

// CFF2: indexes count with 32 bits, DICT operators are the same.
Buffer index2(const std::vector<Buffer>& items) {
    auto data = index(items);
    data.insert(data.begin(), 2, 0);
    return data;
}

void words(Buffer& out, std::initializer_list<int> values) {
    for (const int v : values) {
        out.push_back(static_cast<std::uint8_t>(v >> 8));
        out.push_back(static_cast<std::uint8_t>(v));
    }
}

// One axis with a region up to 1 and one down to -1. Subtable 0 blends both,
// subtable 1 the second alone.
Buffer cff2_table(const Buffer& glyph) {
    const auto chars = index2({{}, glyph});
    Buffer store;
    words(store, {0, 1, 0, 16, 2, 0, 32, 0, 42}); // length, then the store
    words(store, {1, 2, 0, 16384, 16384, -16384, -16384, 0});
    words(store, {0, 0, 2, 0, 1, 0, 0, 1, 1});
    const auto array = [](unsigned at) {
        Buffer dict{145}; // Private DICT of 6 bytes
        dict_integer(dict, at); dict.push_back(18);
        return index2({dict});
    };
    const auto top = [](unsigned chars_at, unsigned array_at, unsigned store_at) {
        Buffer dict;
        dict_integer(dict, chars_at); dict.push_back(17);
        dict_integer(dict, array_at); append(dict, {12,36});
        dict_integer(dict, store_at); dict.push_back(24);
        return dict;
    };
    const auto chars_at = static_cast<unsigned>(5 + top(0,0,0).size() + 4);
    const auto array_at = static_cast<unsigned>(chars_at + chars.size());
    const auto store_at = static_cast<unsigned>(array_at + array(0).size());
    Buffer out{2,0,5,0,static_cast<std::uint8_t>(top(0,0,0).size())};
    append(out, top(chars_at, array_at, store_at));
    append(out, {0,0,0,0}); // empty Global Subr INDEX
    append(out, chars);
    append(out, array(static_cast<unsigned>(store_at + store.size())));
    append(out, store);
    append(out, {149,144,145,140,23,6}); // Private DICT with a blended BlueValues
    return out;
}

void blended_outlines() {
    using glyphometry::Rational;
    using glyphometry::detail::Cff2;
    const auto at = [](const Cff2& face, const Rational& x) { return face.outline(1, std::array{x}); };
    // From (10, 0) a line of 20 + 8a - 4b, where a and b are the two regions.
    const Cff2 face(cff2_table({149,139,21, 159,147,135,140,16,139,5}), 1000, 2, 1);
    check(face.outline(0, std::array{Rational(1)}).contours.empty(), "empty charstring");
    check(at(face, 0).contours[0][0] == glyphometry::Segment{{10,0},{30,0}}, "default outline");
    check(at(face, Rational(1, 3)).contours[0][0].back() == Point{Rational(98, 3), 0}, "first region, exact");
    check(at(face, Rational(-1, 2)).contours[0][0].back() == Point{28, 0}, "second region");
    check(at(face, 1).contours[0].size() == 2, "contour closed without an operator");
    // vsindex 1 leaves one delta per value: -4 on the negative side.
    const Cff2 other(cff2_table({140,15, 149,139,21, 159,135,140,16,139,5}), 1000, 2, 1);
    check(at(other, 1).contours[0][0].back() == Point{30, 0} && at(other, -1).contours[0][0].back() == Point{26, 0},
          "vsindex");
    for (const auto& glyph : {Buffer{149,139,21,159,139,5,14}, Buffer{149,139,21,159,140,12,10,139,5},
                              Buffer{159,147,140,16}, Buffer{141,15}}) {
        bool rejected = false;
        try { (void)at(Cff2(cff2_table(glyph), 1000, 2, 1), 1); } catch (const std::runtime_error&) { rejected = true; }
        check(rejected, "charstring that CFF2 does not allow");
    }
    const auto whole = cff2_table({149,139,21, 159,147,135,140,16,139,5});
    for (std::size_t n = 0; n < whole.size(); ++n) {
        bool rejected = false;
        try { (void)Cff2(std::span(whole).first(n), 1000, 2, 1); } catch (const std::runtime_error&) { rejected = true; }
        check(rejected, "cut CFF2");
    }
}

template<class E, class Function>
void expect(Function f, std::string_view message) {
    try { f(); } catch (const E&) { return; }
    throw std::runtime_error(std::string(message));
}

void failure_cases() {
    expect<std::runtime_error>([]{Cff face(table({14},{139,139,139,12,30}),1000,2);}, "CID font without FDArray");
    expect<glyphometry::Unsupported>([]{Cff face(table({14}),2048,2);}, "unmatched matrix rejected");
    // 0.00048828, as fonts store 1/2048, and 0.00049, which is another scale.
    const Buffer rounded{30,0x0a,0x00,0x04,0x88,0x28,0xff}, other{30,0x0a,0x00,0x04,0x9f};
    const auto matrix = [](const Buffer& scale) {
        Buffer dict = scale;
        append(dict, {139,139}); append(dict, scale); append(dict, {139,139,12,7});
        return dict;
    };
    (void)Cff(table({14},matrix(rounded)),2048,2).outline(1);
    expect<glyphometry::Unsupported>([&]{Cff face(table({14},matrix(other)),2048,2);}, "other scale rejected");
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
        cid_keyed();
        blended_outlines();
        failure_cases();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
