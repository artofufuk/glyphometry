// Build a static, unshaped study subset. The O and diaeresis records are copied
// from the licensed DejaVu Sans 2.35 distribution without point edits.
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <glyphometry/font.hpp>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
using Tables = std::map<std::string, Bytes>;
unsigned get(const Bytes &b, std::size_t at, unsigned n) {
  unsigned v = 0;
  for (unsigned i = 0; i < n; ++i)
    v = (v << 8) | b.at(at + i);
  return v;
}
void put(Bytes &b, std::size_t at, unsigned n, unsigned v) {
  while (n) {
    b.at(at + --n) = static_cast<std::uint8_t>(v);
    v >>= 8;
  }
}
void append(Bytes &b, unsigned n, unsigned v) {
  const auto start = b.size();
  b.resize(start + n);
  put(b, start, n, v);
}
void words(Bytes &b, std::initializer_list<int> vs) {
  for (int v : vs)
    append(b, 2, v);
}
std::uint32_t checksum(const Bytes &b) {
  std::uint32_t sum = 0;
  for (std::size_t i = 0; i < b.size(); ++i)
    sum += std::uint32_t(b[i]) << (24 - 8 * (i % 4));
  return sum;
}
Tables directory(const Bytes &b) {
  Tables t;
  for (unsigned i = 0; i < get(b, 4, 2); ++i) {
    auto off = 12 + 16 * i;
    std::string tag(b.begin() + off, b.begin() + off + 4);
    auto pos = get(b, off + 8, 4), size = get(b, off + 12, 4);
    t.emplace(tag, Bytes(b.begin() + pos, b.begin() + pos + size));
  }
  return t;
}
Bytes renamed() {
  const std::map<int, std::string> names{
      {0, "Original outlines copyright Bitstream, Inc. and contributors. See "
          "accompanying LICENSE-2.35.txt."},
      {1, "Glyphometry Curve Controls"},
      {2, "Regular"},
      {3, "Glyphometry Curve Controls 1"},
      {4, "Glyphometry Curve Controls Regular"},
      {5, "Version 1.0"},
      {6, "GlyphometryCurveControls-Regular"}};
  Bytes out, strings;
  words(out, {0, static_cast<int>(names.size()),
              static_cast<int>(6 + 12 * names.size())});
  for (auto &[id, value] : names) {
    words(out, {3, 1, 1033, id, static_cast<int>(2 * value.size()),
                static_cast<int>(strings.size())});
    for (unsigned char ch : value)
      append(strings, 2, ch);
  }
  out.insert(out.end(), strings.begin(), strings.end());
  return out;
}
Bytes font(const Bytes &original) {
  const auto source = directory(original);
  Tables t;
  for (auto tag :
       {"head", "maxp", "OS/2", "hhea", "cvt ", "fpgm", "prep", "gasp", "post"})
    t[tag] = source.at(tag);
  t["name"] = renamed();
  put(t["head"], 8, 4, 0);
  put(t["head"], 40, 2, 1497);
  put(t["head"], 42, 2, 2245);
  put(t["head"], 36, 2, -809);
  put(t["head"], 38, 2, static_cast<std::uint16_t>(-362));
  t["post"].resize(32);
  put(t["post"], 0, 4, 0x30000);
  constexpr unsigned count = 5912;
  put(t["maxp"], 4, 2, count);
  put(t["hhea"], 34, 2, count);
  put(t["OS/2"], 64, 2, 0xd6);
  put(t["OS/2"], 66, 2, 0xd6);
  auto &cmap = t["cmap"];
  words(cmap, {0, 1, 3, 10});
  append(cmap, 4, 12);
  words(cmap, {12, 0});
  for (auto n : {28, 0, 1, 0xd6, 0xd6, 152})
    append(cmap, 4, n);

  auto record = [&](unsigned gid) {
    const auto &loc = source.at("loca");
    const auto &glyf = source.at("glyf");
    return Bytes(glyf.begin() + get(loc, 4 * gid, 4),
                 glyf.begin() + get(loc, 4 * (gid + 1), 4));
  };
  auto original_root = record(152);
  if (get(original_root, 12, 2) != 50 || get(original_root, 18, 2) != 5910 ||
      get(original_root, 16, 2) != 0x1107)
    throw std::runtime_error("unexpected pinned composite layout");
  std::map<unsigned, Bytes> records{{0, record(0)},       {50, record(50)},
                                    {152, original_root}, {153, original_root},
                                    {154, original_root}, {5910, record(5910)},
                                    {5911, record(5910)}};
  put(records[153], 18, 2, 5911);
  auto &scale = records[154];
  scale.resize(
      24); // Remove instructions designed for the original unscaled component.
  put(scale, 16, 2,
      0x100f); // Word XY offsets, unscaled offset, uniform F2DOT14 scale.
  put(scale, 8, 2, 2245);
  append(scale, 2, 20480);
  for (unsigned i = 0; i < count; ++i) {
    append(t["loca"], 4, t["glyf"].size());
    if (auto it = records.find(i); it != records.end()) {
      const auto &r = it->second;
      t["glyf"].insert(t["glyf"].end(), r.begin(), r.end());
      while (t["glyf"].size() % 4)
        t["glyf"].push_back(0);
      unsigned metrics_gid = i == 5911 ? 5910 : i == 153 || i == 154 ? 152 : i;
      append(t["hmtx"], 4, get(source.at("hmtx"), 4 * metrics_gid, 4));
    } else
      append(t["hmtx"], 4, 0);
  }
  append(t["loca"], 4, t["glyf"].size());
  unsigned n = t.size(), power = 1, exponent = 0;
  while (2 * power <= n) {
    power *= 2;
    ++exponent;
  }
  Bytes out;
  append(out, 4, 0x10000);
  words(out, {int(n), int(16 * power), int(exponent), int(16 * (n - power))});
  out.resize(12 + 16 * n);
  unsigned rec = 12, head = 0;
  for (auto &[tag, data] : t) {
    std::copy(tag.begin(), tag.end(), out.begin() + rec);
    put(out, rec + 4, 4, checksum(data));
    put(out, rec + 8, 4, out.size());
    put(out, rec + 12, 4, data.size());
    if (tag == "head")
      head = out.size();
    out.insert(out.end(), data.begin(), data.end());
    while (out.size() % 4)
      out.push_back(0);
    rec += 16;
  }
  put(out, head + 8, 4, 0xb1b0afba - checksum(out));
  return out;
}
} // namespace
int main(int argc, char **argv) try {
  if (argc != 3)
    throw std::runtime_error(
        "usage: make_real_control_font DEJAVU-2.35.TTF OUTPUT.TTF");
  std::ifstream in(argv[1], std::ios::binary);
  Bytes src{std::istreambuf_iterator<char>(in), {}};
  if (glyphometry::Font(src).sha256() !=
      "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22")
    throw std::runtime_error("unexpected font bytes");
  auto data = font(src);
  std::ofstream out(argv[2], std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out.write(reinterpret_cast<const char *>(data.data()), data.size());
  out.close();
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
