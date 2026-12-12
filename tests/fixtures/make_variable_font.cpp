#include "variable_font.hpp"

#include <fstream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const auto bytes = glyphometry::fixtures::variable_font();
    std::ofstream out(argv[1], std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    return out ? 0 : 1;
}
