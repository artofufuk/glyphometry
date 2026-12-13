#include "../fixtures/variable_font.hpp"
#include "sha256.hpp"
#include <glyphometry/grid_bounds.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <bit>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <thread>

namespace {
using namespace glyphometry;
using fixtures::variable_data::put32;
using fixtures::variable_data::Tables;
using fixtures::variable_data::words;

void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

template <class F> void rejects(F f) {
    try {
        f();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("malformed font accepted");
}

Tables fixture() {
    return fixtures::variable_tables(fixtures::VariableCase::standard);
}

void ownership() {
    auto data = fixtures::variable_font();
    const auto digest = detail::sha256(data);
    const Font font(data);
    const FontCoverage index(data);
    std::fill(data.begin(), data.end(), 0);
    check(font.glyph_id(0x49) == 1 && index.glyph_id(0x2161) == 2, "source lifetime");
    check(!index.glyph_id(0x49, 0xfe0f) && !font.glyph_id(0x110000), "absent mapping");
    check(font.sha256() == digest && font.names().at(1) == "glyph00001", "delayed metadata");
    auto tables = fixture();
    tables.erase("cmap");
    const auto missing = fixtures::variable_data::sfnt(tables);
    check(!FontCoverage(missing).glyph_id(0x49) && Font(missing).mappings().empty(), "empty coverage");
    tables = fixture();
    tables["maxp"].resize(5);
    rejects([&] { (void)FontCoverage(fixtures::variable_data::sfnt(tables)); });
    tables = fixture();
    tables["cmap"].pop_back();
    rejects([&] { (void)FontCoverage(fixtures::variable_data::sfnt(tables)); });
    rejects([&] { (void)Font(fixtures::variable_data::sfnt(tables)); });
    auto broken = fixtures::variable_font();
    put32(broken, 20, 0xffffffffu);
    rejects([&] { (void)FontCoverage(broken); });
    rejects([&] { (void)Font(broken); });
}

void names() {
    auto tables = fixture();
    auto &post = tables["post"];
    post[1] = 2;
    words(post, {3, 0, 259, 258});
    post.insert(post.end(), {3, 't', 'w', 'o', 3, 'o', 'n', 'e'});
    const Font valid(fixtures::variable_data::sfnt(tables));
    check(valid.has_stored_names() && valid.names() == std::vector<std::string>{".notdef", "one", "two"},
          "post order");
    post[39] = 3;
    const Font duplicate(fixtures::variable_data::sfnt(tables));
    check(!duplicate.has_stored_names() && duplicate.names().at(1) == "glyph00001", "duplicate post names");
    post.back() = 0;
    rejects([&] { (void)Font(fixtures::variable_data::sfnt(tables)); });
    post.pop_back();
    rejects([&] { (void)Font(fixtures::variable_data::sfnt(tables)); });
    post.resize(32);
    post[2] = 0x50;
    words(post, {3, 0x0000, 0x0000});
    check(Font(fixtures::variable_data::sfnt(tables)).names().at(1) == ".null", "post 2.5");
    post[34] = 0xff;
    rejects([&] { (void)Font(fixtures::variable_data::sfnt(tables)); });
}

void name_bytes() {
    for (unsigned n = 1; n <= 19; ++n) {
        auto tables = fixture();
        auto &post = tables["post"];
        post[1] = 2;
        words(post, {3, 0, 258, 259});
        post.push_back(static_cast<std::uint8_t>(n));
        const auto start = post.size();
        post.insert(post.end(), n, '!');
        post.push_back(10);
        post.insert(post.end(), 10, '~');
        for (unsigned i = 0; i < n; ++i) {
            for (auto c : {0, 32, 33, 126, 127, 128, 255}) {
                post[start + i] = static_cast<std::uint8_t>(c);
                const auto bytes = fixtures::variable_data::sfnt(tables);
                if (c < 33 || c > 126)
                    rejects([&] { (void)Font(bytes); });
                else
                    check(Font(bytes).names().at(1).at(i) == c, "name character");
            }
            post[start + i] = '!';
        }
    }
}

void shared_metadata() {
    const auto data = fixtures::variable_font();
    const auto hash = detail::sha256(data);
    const Font font(data);
    std::array<std::thread, 8> threads;
    std::barrier ready(static_cast<std::ptrdiff_t>(threads.size()));
    std::atomic<bool> ok{true};
    for (std::size_t i = 0; i < threads.size(); ++i) {
        threads[i] = std::thread([copy = font, i, &ok, &hash, &ready] {
            ready.arrive_and_wait();
            for (int step = 0; step < 96; ++step) {
                switch ((i + step) % 3) {
                case 0:
                    if (copy.names().at(2) != "glyph00002" || copy.has_stored_names())
                        ok = false;
                    break;
                case 1:
                    if (copy.mappings().at({0x2161}) != 2 || copy.glyph_id(0x49) != 1)
                        ok = false;
                    break;
                case 2:
                    if (copy.sha256() != hash)
                        ok = false;
                    break;
                }
            }
        });
    }
    for (auto &t : threads)
        t.join();
    const auto copy = font;
    check(ok && &copy.names() == &font.names() && &copy.mappings() == &font.mappings() &&
              &copy.sha256() == &font.sha256(),
          "shared metadata");
}

void controls() {
    using I = std::int64_t;
    std::vector<FixedPoint> points;
    check(!control_bounds(points), "empty control box");
    std::mt19937_64 rng(0x3fd7);
    for (std::size_t n = 1; n <= 257; ++n) {
        points.resize(n);
        for (auto &p : points)
            p = {std::bit_cast<I>(static_cast<std::uint64_t>(rng())),
                 std::bit_cast<I>(static_cast<std::uint64_t>(rng()))};
        points[n / 2].x = std::numeric_limits<I>::min();
        points.back().y = std::numeric_limits<I>::max();
        const auto [x0, x1] =
            std::minmax_element(points.begin(), points.end(), [](auto a, auto b) { return a.x < b.x; });
        const auto [y0, y1] =
            std::minmax_element(points.begin(), points.end(), [](auto a, auto b) { return a.y < b.y; });
        check(control_bounds(points) == GridBox{x0->x, y0->y, x1->x, y1->y}, "full-width control box");
    }
}

void digests() {
    const auto sha = [](std::string_view text) {
        return detail::sha256({reinterpret_cast<const std::uint8_t *>(text.data()), text.size()});
    };
    check(sha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "empty SHA-256");
    check(sha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256");
    check(sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "two-block padding");
    check(sha(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
          "multi-block SHA-256");
}
} // namespace

int main() try {
    ownership();
    names();
    name_bytes();
    shared_metadata();
    controls();
    digests();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
