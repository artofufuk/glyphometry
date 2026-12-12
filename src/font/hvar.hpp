#pragma once

#include "gvar.hpp"
#include <functional>

namespace glyphometry::sfnt {

// The font retains the HVAR bytes. Decode region supports once and keep
// the delta sets in their original, directly addressable row format.
class Hvar {
public:
    Hvar(Bytes table, unsigned axes);
    [[nodiscard]] Rational advance_delta(unsigned gid, std::span<const Rational> normalized) const;
    using Visitor = std::function<void(std::span<const TupleAxis>, std::int32_t)>;
    void visit_deltas(unsigned gid, const Visitor &visit) const;

private:
    struct Rows {
        Bytes columns, data;
        std::size_t row_size;
        unsigned count, words;
        bool long_words;
    };
    unsigned axes_, entry_size_{}, inner_bits_{};
    Bytes mapping_;
    std::vector<TupleAxis> regions_;
    std::vector<std::optional<Rows>> sets_;
};

} // namespace glyphometry::sfnt
