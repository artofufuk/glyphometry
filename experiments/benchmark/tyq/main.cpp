#include <glyphometry/tyq.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace glyphometry::tyq;

int main(int argc, char **argv) try {
    if (argc != 3 && !(argc == 4 && std::string_view(argv[3]) == "--bytes"))
        throw std::invalid_argument("usage: tyq-render ADDRESS FILE.tyq [--bytes]");
    const auto publisher = parse_address(argv[1]);
    std::ifstream input(argv[2], std::ios::binary | std::ios::ate);
    const auto length = input.tellg();
    if (length <= 0 || length > 16 * 1024 * 1024 + 1432)
        throw std::runtime_error("Missing or oversized publication");
    Bytes bytes(static_cast<std::size_t>(length));
    if (!input.seekg(0).read(reinterpret_cast<char *>(bytes.data()), length))
        throw std::runtime_error("Cannot read publication");
    const auto font = VerifiedFont::open(bytes, publisher);
    const auto first = font.program().first_ppem * 64u;
    const auto last = font.program().last_ppem * 64u;
    const auto size = font.render(first).ttf.size();
    const auto count = last - first + 1;
    if (argc == 4) {
        for (auto i = first; i <= last; ++i) {
            const auto instance = font.render(i);
            if (instance.ttf.size() != size ||
                !std::cout.write(reinterpret_cast<const char *>(instance.ttf.data()), size))
                throw std::runtime_error("Cannot stream fixed-size instances");
        }
        return 0;
    }

    const auto sweep = [&] {
        std::int64_t sum = 0;
        for (auto i = first; i <= last; ++i) {
            const auto instance = font.render(i);
            sum += instance.pairs.front().adjustment + instance.ttf.at(16);
        }
        return sum;
    };
    const auto expected = sweep();
    const auto passes = 1 + 128u * 1024u * 1024u / (size * count);
    const auto begin = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < passes; ++i)
        if (sweep() != expected)
            throw std::runtime_error("Inconsistent render");
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    const double ns = std::chrono::duration<double, std::nano>(elapsed).count();
    std::cout << "publication " << font.sha256() << "\nttf_bytes " << size << "\nsizes " << count
              << "\nsweeps " << passes << "\nns_per_render " << ns / (count * passes) << '\n';
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
