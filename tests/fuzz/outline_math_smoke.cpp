// Replays the outline fuzz target on a fixed set of inputs so that every
// ctest run exercises it, without libFuzzer. The first inputs are findings
// kept as regressions; the rest come from a fixed pseudo random sequence.
// A hang shows up as a test timeout.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size);

namespace {

// nearest() never finished: the query sat on the line of three collinear
// controls of a retracted-handle cubic, outside the controls.
const std::vector<std::vector<std::uint8_t>> findings{
    {76, 145, 105, 200, 233, 252, 22, 95, 24, 96, 198, 26, 63, 19, 169, 184, 247, 93, 62},
};

std::uint64_t state = 0x9e3779b97f4a7c15u;
std::uint8_t next_byte() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return static_cast<std::uint8_t>(state >> 24);
}

} // namespace

int main(int argc, char **argv) {
    const long count = argc > 1 ? std::strtol(argv[1], nullptr, 10) : 400;
    for (const auto &input : findings)
        LLVMFuzzerTestOneInput(input.data(), input.size());
    for (long i = 0; i < count; ++i) {
        std::vector<std::uint8_t> input(8 + next_byte() % 120);
        for (auto &b : input)
            b = next_byte();
        LLVMFuzzerTestOneInput(input.data(), input.size());
    }
    std::printf("replayed %zu findings and %ld generated inputs\n", findings.size(), count);
    return 0;
}
