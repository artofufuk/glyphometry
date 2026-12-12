# glyphometry

C++20 library for measuring and comparing glyph outlines. It reads static
TrueType and supported CFF1 outlines, works in rational design coordinates
and provides a separate verifier for geometric certificates.

## build

Requires CMake 3.20 or later, a C++20 compiler and Boost headers 1.75 or later.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

## use with cmake

```cmake
find_package(glyphometry 0.18 CONFIG REQUIRED COMPONENTS core)
target_link_libraries(my_program PRIVATE glyphometry::glyphometry)
```

Request the `verifier` component and link `glyphometry::verifier` for
independent replay. Set `GLYPHOMETRY_BUILD_SHARED_C_API=ON` to build the
shared C11 library.

## example

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/shape.hpp>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const glyphometry::Font font(argv[1]);
    const auto a = font.outline(font.mappings().at({0x41}));
    const auto b = font.outline(font.mappings().at({0x2200}));
    const auto result = glyphometry::match_shapes(a, b);
    if (result.status != glyphometry::ShapeStatus::complete) return 3;
    return result.matches.empty() ? 1 : 0;
}
```

With `fixtures/historical/DejaVuSans-2.35.ttf`, this returns 0. The one
exact map from A to ∀ is `(x, 1493 - y)`. Each match includes a matrix
and a partition of both input paths into corresponding Bézier pieces.

## reference

- [C++ geometry and C11 interface](docs/library.md)
- [Tangent continuity and new corners across two design axes](docs/joins.md)
- [Signed area and orientation across two design axes](docs/area.md)
- [Minimum clearance](docs/sweep.md) and [first contact along an interpolation axis](docs/contact.md)
- [Affine equivalence and outline indexing](docs/shapes.md)
- [Area, overlap and ink changes](docs/ink.md)
- [Font comparisons and mark placement](docs/examples.md)
- [Supported geometry and limits](docs/geometry.md)
- [Experiments](docs/experiments.md) and [validation](VALIDATION.md)
- [Changes](docs/changes.md) and [MIT license](LICENSE)
