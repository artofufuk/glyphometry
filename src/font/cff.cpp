#include "cff.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <map>
#include <set>
#include <string_view>

namespace glyphometry::detail {
namespace {
using Bytes = std::span<const std::uint8_t>;
using Index = std::vector<Bytes>;
using Args = std::vector<Rational>;
using Dict = std::map<unsigned, Args>;

#include "cff_charset.inc"

[[noreturn]] void malformed(const char* reason) {
    throw std::runtime_error(std::string("Invalid CFF: ") + reason);
}

class Reader {
    Bytes data_;
    std::size_t pos_{};
public:
    explicit Reader(Bytes data) : data_(data) {}
    bool more() const { return pos_ < data_.size(); }
    Bytes take(std::size_t n) {
        if (n > data_.size() - pos_) malformed("truncated field");
        auto result = data_.subspan(pos_, n);
        pos_ += n;
        return result;
    }
    unsigned byte() { return take(1).front(); }
    std::uint32_t word(unsigned count) {
        std::uint32_t n = 0;
        for (auto b : take(count)) n = (n << 8) | b;
        return n;
    }
};

Bytes from(Bytes data, std::size_t offset) {
    if (offset > data.size()) malformed("offset outside table");
    return data.subspan(offset);
}

Index read_index(Reader& in) {
    auto count = in.word(2);
    if (count == 0) return {};
    unsigned width = in.byte();
    if (width == 0 || width > 4) malformed("bad INDEX offset size");
    std::vector<std::uint32_t> offsets;
    offsets.reserve(count + 1);
    for (unsigned i = 0; i <= count; ++i) offsets.push_back(in.word(width));
    if (offsets.front() != 1 || !std::is_sorted(offsets.begin(), offsets.end()))
        malformed("bad INDEX offsets");
    auto block = in.take(offsets.back() - 1);
    Index result;
    result.reserve(count);
    for (unsigned i = 0; i < count; ++i)
        result.push_back(block.subspan(offsets[i] - 1, offsets[i + 1] - offsets[i]));
    return result;
}

Rational compact_int(Reader& in, unsigned b) {
    if (b == 28) return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(in.word(2)));
    if (b >= 32 && b <= 246) return static_cast<int>(b) - 139;
    if (b >= 247 && b <= 250) return (b - 247) * 256 + in.byte() + 108;
    if (b >= 251 && b <= 254) return -static_cast<int>((b - 251) * 256 + in.byte() + 108);
    malformed("invalid integer");
}

Rational real_number(Reader& in) {
    std::string text;
    bool done = false;
    while (!done) {
        unsigned b = in.byte();
        for (unsigned n : {b >> 4, b & 15}) {
            if (n == 15) { done = true; break; }
            if (n < 10) text.push_back(static_cast<char>('0' + n));
            else if (n == 10) text += '.';
            else if (n == 11) text += 'E';
            else if (n == 12) text += "E-";
            else if (n == 14) text += '-';
            else malformed("reserved decimal nibble");
            if (text.size() > 80) throw Unsupported("CFF decimal exceeds precision limit");
        }
    }
    std::size_t i = 0;
    bool negative = !text.empty() && text.front() == '-';
    if (negative) ++i;
    Rational value = 0;
    bool dot = false, digits = false;
    int power = 0;
    while (i < text.size() && text[i] != 'E') {
        char c = text[i++];
        if (c == '.' && !dot) { dot = true; continue; }
        if (c < '0' || c > '9') malformed("invalid decimal mantissa");
        value = value * 10 + (c - '0');
        digits = true;
        if (dot) --power;
    }
    if (!digits) malformed("missing decimal mantissa");
    if (i < text.size()) {
        ++i;
        bool minus = i < text.size() && text[i] == '-';
        if (minus) ++i;
        if (i == text.size()) malformed("missing decimal exponent");
        int exp = 0;
        while (i < text.size()) {
            char c = text[i++];
            if (c < '0' || c > '9') malformed("invalid exponent");
            exp = exp * 10 + (c - '0');
            if (exp > 128) throw Unsupported("CFF exponent exceeds precision limit");
        }
        power += minus ? -exp : exp;
    }
    while (power < 0) { value /= 10; ++power; }
    while (power > 0) { value *= 10; --power; }
    return negative ? -value : value;
}

Dict read_dict(Bytes data) {
    Reader in(data);
    Dict out;
    Args values;
    while (in.more()) {
        unsigned b = in.byte();
        if (b <= 21) {
            if (b == 12) b = 0x0c00 + in.byte();
            if (!out.emplace(b, std::move(values)).second) malformed("duplicate DICT operator");
            values.clear();
        } else {
            if (values.size() >= 48) malformed("DICT operand stack full");
            if (b == 29) values.emplace_back(std::bit_cast<std::int32_t>(in.word(4)));
            else if (b == 30) values.push_back(real_number(in));
            else values.push_back(compact_int(in, b));
        }
    }
    if (!values.empty()) malformed("unfinished DICT");
    return out;
}

int integer(const Rational& x) {
    if (denominator(x) != 1 || x < std::numeric_limits<int>::min() ||
        x > std::numeric_limits<int>::max()) malformed("expected an integer operand");
    return x.convert_to<int>();
}

unsigned offset(const Rational& x) {
    int n = integer(x);
    if (n < 0) malformed("negative offset");
    return static_cast<unsigned>(n);
}

unsigned field(const Dict& dict, unsigned op, unsigned fallback) {
    auto it = dict.find(op);
    if (it == dict.end()) return fallback;
    if (it->second.size() != 1) malformed("bad DICT field arity");
    return offset(it->second[0]);
}

std::vector<std::string> glyph_names(Bytes table, unsigned where, std::size_t count,
                                     const Index& strings) {
    std::vector<unsigned> sids{0};
    if (where <= 2) {
        if (where == 0) {
            if (count > 229) malformed("bad ISOAdobe charset length");
            for (unsigned i = 1; i < count; ++i) sids.push_back(i);
        } else {
            std::span<const std::uint16_t> all = where == 1
                ? std::span<const std::uint16_t>(expert_sids) : std::span<const std::uint16_t>(subset_sids);
            if (count > all.size()) malformed("bad predefined charset length");
            sids.assign(all.begin(), all.begin() + count);
        }
    } else {
        Reader in(from(table, where));
        auto format = in.byte();
        if (format > 2) malformed("unknown charset format");
        while (sids.size() < count) {
            unsigned first = in.word(2);
            unsigned following = format ? in.word(format) : 0;
            if (first + following > 65535 || following >= count - sids.size())
                malformed("charset range too long");
            for (unsigned n = 0; n <= following; ++n) sids.push_back(first + n);
        }
    }
    std::vector<std::string> result;
    std::set<std::string> seen;
    for (auto sid : sids) {
        std::string name;
        if (sid < std::size(standard_names)) name = standard_names[sid];
        else {
            auto i = sid - std::size(standard_names);
            if (i >= strings.size()) malformed("unassigned string ID");
            const auto bytes = strings[i];
            if (bytes.empty() || bytes.size() > 127 ||
                std::any_of(bytes.begin(), bytes.end(), [](auto c) { return c < 33 || c > 126; }))
                malformed("invalid glyph name");
            name.assign(bytes.begin(), bytes.end());
        }
        if (!seen.insert(name).second) malformed("duplicate glyph name");
        result.push_back(std::move(name));
    }
    return result;
}

class CharString {
    const Index& local_;
    const Index& global_;
    Outline shape_;
    Contour contour_;
    Point point_{};
    bool moved_ = false;
    bool width_read_ = false;
    bool finished_ = false;
    Args stack_;
    std::array<std::optional<Rational>, 32> storage_{};
    std::size_t hints_ = 0, operations_ = 0, segments_ = 0;

    void count(bool ok) const {
        if (!ok) malformed("incorrect Type 2 operand count");
    }
    void push(Rational value) {
        if (stack_.size() >= 48) malformed("Type 2 operand stack full");
        // A result outside the fixed number grid can round differently across interpreters.
        Rational scaled = value * 65536;
        if (denominator(scaled) != 1 || scaled < std::numeric_limits<std::int32_t>::min() ||
            scaled > std::numeric_limits<std::int32_t>::max())
            throw Unsupported("Type 2 arithmetic exceeds fixed-point precision");
        stack_.push_back(std::move(value));
    }
    Rational pop() {
        if (stack_.empty()) malformed("empty Type 2 operand stack");
        auto v = stack_.back();
        stack_.pop_back();
        return v;
    }
    void width(bool present) {
        if (!width_read_ && present) stack_.erase(stack_.begin());
        width_read_ = true;
    }
    void close() {
        if (!contour_.empty()) {
            const Point start = contour_.front().front();
            if (point_ != start) contour_.push_back({point_, start});
            shape_.contours.push_back(std::move(contour_));
            contour_.clear();
        }
        moved_ = false;
    }
    void extend(const Rational& dx, const Rational& dy) {
        point_.x += dx;
        point_.y += dy;
    }
    void start_segment() {
        if (!moved_) malformed("outline segment before moveto");
        if (++segments_ > 32768) throw Unsupported("CFF outline segment limit");
    }
    void line(const Rational& dx, const Rational& dy) {
        start_segment();
        Point old = point_;
        extend(dx, dy);
        contour_.push_back({old, point_});
    }
    void curve(const Rational& dx1, const Rational& dy1, const Rational& dx2,
               const Rational& dy2, const Rational& dx3, const Rational& dy3) {
        start_segment();
        Segment s{point_};
        extend(dx1, dy1); s.push_back(point_);
        extend(dx2, dy2); s.push_back(point_);
        extend(dx3, dy3); s.push_back(point_);
        contour_.push_back(std::move(s));
    }
    void draw(unsigned op) {
        const Args& a = stack_;
        const std::size_t n = a.size();
        switch (op) {
        case 5: // rlineto
            count(n >= 2 && n % 2 == 0);
            for (std::size_t i = 0; i < n; i += 2) line(a[i], a[i+1]);
            break;
        case 6: case 7: { // hlineto / vlineto
            count(n >= 1);
            bool horizontal = op == 6;
            for (const auto& d : a) {
                if (horizontal) line(d, 0); else line(0, d);
                horizontal = !horizontal;
            }
            break;
        }
        case 8: case 24: { // rrcurveto / rcurveline
            const std::size_t tail = op == 24 ? 2 : 0;
            count(n >= 6 + tail && (n - tail) % 6 == 0);
            for (std::size_t i = 0; i < n-tail; i += 6)
                curve(a[i], a[i+1], a[i+2], a[i+3], a[i+4], a[i+5]);
            if (tail) line(a[n-2], a[n-1]);
            break;
        }
        case 25: // rlinecurve
            count(n >= 8 && n % 2 == 0);
            for (std::size_t i = 0; i < n-6; i += 2) line(a[i], a[i+1]);
            curve(a[n-6], a[n-5], a[n-4], a[n-3], a[n-2], a[n-1]);
            break;
        case 26: case 27: { // vvcurveto / hhcurveto
            count(n >= 4 && n % 4 <= 1);
            std::size_t i = n % 4;
            Rational extra = i ? a[0] : Rational(0);
            for (; i < n; i += 4) {
                if (op == 26) curve(extra, a[i], a[i+1], a[i+2], 0, a[i+3]);
                else curve(a[i], extra, a[i+1], a[i+2], a[i+3], 0);
                extra = 0;
            }
            break;
        }
        case 30: case 31: { // vhcurveto / hvcurveto
            count(n >= 4 && n % 4 <= 1);
            bool horizontal = op == 31;
            for (std::size_t i = 0; i + 3 < n; i += 4) {
                Rational tail = i + 5 == n ? a.back() : Rational(0);
                if (horizontal) curve(a[i], 0, a[i+1], a[i+2], tail, a[i+3]);
                else curve(0, a[i], a[i+1], a[i+2], a[i+3], tail);
                horizontal = !horizontal;
            }
            break;
        }
        default: throw Unsupported("Unsupported Type 2 drawing operator");
        }
    }

    void flex(unsigned op) {
        const Args& a = stack_;
        switch (op) {
        case 34:
            count(a.size() == 7);
            curve(a[0], 0, a[1], a[2], a[3], 0);
            curve(a[4], 0, a[5], -a[2], a[6], 0);
            break;
        case 35:
            count(a.size() == 13);
            curve(a[0], a[1], a[2], a[3], a[4], a[5]);
            curve(a[6], a[7], a[8], a[9], a[10], a[11]);
            break;
        case 36:
            count(a.size() == 9);
            curve(a[0], a[1], a[2], a[3], a[4], 0);
            curve(a[5], 0, a[6], a[7], a[8], -(a[1]+a[3]+a[7]));
            break;
        case 37: {
            count(a.size() == 11);
            Rational sx = a[0]+a[2]+a[4]+a[6]+a[8];
            Rational sy = a[1]+a[3]+a[5]+a[7]+a[9];
            bool horizontal = abs(sx) > abs(sy);
            curve(a[0], a[1], a[2], a[3], a[4], a[5]);
            curve(a[6], a[7], a[8], a[9], horizontal ? a[10] : -sx, horizontal ? -sy : a[10]);
            break;
        }
        }
        stack_.clear();
    }

    void escaped(unsigned op) {
        if (op >= 34 && op <= 37) { flex(op); return; }
        switch (op) {
        case 0: return; // obsolete dotsection
        case 3: case 4: case 10: case 11: case 12: case 15: case 24: {
            Rational b = pop(), a = pop();
            switch (op) {
            case 3: push(a != 0 && b != 0); break;
            case 4: push(a != 0 || b != 0); break;
            case 10: push(a+b); break;
            case 11: push(a-b); break;
            case 12: if (b == 0) malformed("division by zero"); push(a/b); break;
            case 15: push(a == b); break;
            case 24: push(a*b); break;
            }
            return;
        }
        case 5: push(pop() == 0); return;
        case 9: push(abs(pop())); return;
        case 14: push(-pop()); return;
        case 18: pop(); return;
        case 20: case 21: {
            int i = integer(pop());
            if (i < 0 || i >= 32) malformed("transient storage index");
            if (op == 20) storage_[i] = pop();
            else if (storage_[i]) push(*storage_[i]);
            else throw Unsupported("Uninitialized Type 2 transient value");
            return;
        }
        case 22: {
            Rational v2 = pop(), v1 = pop(), s2 = pop(), s1 = pop();
            push(v1 <= v2 ? s1 : s2);
            return;
        }
        case 27: count(!stack_.empty()); push(stack_.back()); return;
        case 28: count(stack_.size() >= 2); std::iter_swap(stack_.end()-1, stack_.end()-2); return;
        case 29: {
            int i = integer(pop());
            count(!stack_.empty() && i < static_cast<int>(stack_.size()));
            push(stack_[stack_.size()-1-static_cast<unsigned>(std::max(i, 0))]);
            return;
        }
        case 30: {
            int j = integer(pop()), n = integer(pop());
            count(n > 0 && n <= static_cast<int>(stack_.size()));
            j %= n;
            if (j < 0) j += n;
            std::rotate(stack_.end()-n, stack_.end()-j, stack_.end());
            return;
        }
        default: throw Unsupported("Unsupported Type 2 escaped operator " + std::to_string(op));
        }
    }
    void interpret(Bytes code, unsigned depth) {
        if (depth > 10) throw Unsupported("Type 2 subroutine nesting limit");
        Reader in(code);
        while (in.more()) {
            if (++operations_ > 100000) throw Unsupported("Type 2 operation limit");
            unsigned b = in.byte();
            if (b == 28 || b >= 32) {
                if (b == 255) push(Rational(std::bit_cast<std::int32_t>(in.word(4))) / 65536);
                else push(compact_int(in,b));
                continue;
            }
            switch (b) {
            case 1: case 3: case 18: case 23: case 19: case 20:
                width(stack_.size() % 2 != 0);
                count(stack_.size() % 2 == 0);
                hints_ += stack_.size()/2;
                if (hints_ > 96) malformed("too many stem hints");
                if (b == 19 || b == 20) in.take((hints_ + 7) / 8);
                break;
            case 4: case 21: case 22: {
                std::size_t n = b == 21 ? 2 : 1;
                width(stack_.size() == n + 1);
                count(stack_.size() == n);
                close();
                if (b == 4) extend(0, stack_[0]);
                if (b == 22) extend(stack_[0], 0);
                if (b == 21) extend(stack_[0], stack_[1]);
                moved_ = true;
                break;
            }
            case 10: case 29: {
                const Index& subrs = b == 10 ? local_ : global_;
                int bias = subrs.size() < 1240 ? 107 : subrs.size() < 33900 ? 1131 : 32768;
                std::int64_t sub = std::int64_t(integer(pop())) + bias;
                if (sub < 0 || static_cast<std::size_t>(sub) >= subrs.size()) malformed("bad subroutine index");
                interpret(subrs[static_cast<std::size_t>(sub)], depth + 1);
                if (finished_) return;
                continue;
            }
            case 11:
                if (depth == 0) malformed("return outside subroutine");
                return;
            case 12:
                escaped(in.byte());
                continue;
            case 14:
                width(stack_.size() == 1 || stack_.size() == 5);
                if (stack_.size() == 4) throw Unsupported("Legacy CFF composite endchar");
                count(stack_.empty());
                close();
                finished_ = true;
                return;
            default: draw(b);
            }
            stack_.clear();
        }
        malformed("unterminated charstring or subroutine");
    }
public:
    CharString(const Index& local, const Index& global, unsigned upem)
        : local_(local), global_(global) { shape_.units_per_em = upem; }
    Outline read(Bytes code) { interpret(code, 0); return std::move(shape_); }
};
} // namespace

struct Cff::Impl {
    std::vector<std::uint8_t> storage;
    Index glyphs, local, global;
    std::vector<std::string> names;
    unsigned upem;

    Impl(Bytes input, unsigned units, std::size_t count)
        : storage(input.begin(), input.end()), upem(units) {
        Bytes table(storage);
        Reader header(table);
        if (header.byte() != 1) throw Unsupported("Static CFF1 required");
        unsigned minor = header.byte(), length = header.byte(), width = header.byte();
        if (minor != 0) throw Unsupported("Unknown CFF1 minor version");
        if (length < 4 || width == 0 || width > 4 || upem == 0) malformed("invalid header");
        Reader in(from(table, length));
        auto font_names = read_index(in);
        auto top_index = read_index(in);
        if (font_names.size() != 1 || top_index.size() != 1) malformed("expected a single OpenType CFF font");
        auto strings = read_index(in);
        global = read_index(in);
        auto top = read_dict(top_index[0]);
        if (top.contains(0x0c1e)) throw Unsupported("CID-keyed CFF outlines");
        if (top.contains(0x0c14) || field(top, 0x0c06, 2) != 2)
            throw Unsupported("Synthetic or non-Type 2 CFF outlines");
        const Args standard_matrix{Rational(1)/upem, 0, 0, Rational(1)/upem, 0, 0};
        auto matrix = top.find(0x0c07);
        if ((matrix == top.end() && upem != 1000) ||
            (matrix != top.end() && matrix->second != standard_matrix))
            throw Unsupported("CFF font matrix outside the common design-unit frame");
        if (!top.contains(17)) malformed("missing CharStrings");
        Reader char_reader(from(table, field(top,17,0)));
        glyphs = read_index(char_reader);
        if (!count || glyphs.size() != count) malformed("CFF and maxp glyph counts differ");
        names = glyph_names(table, field(top,15,0), count, strings);
        auto priv = top.find(18);
        if (priv != top.end()) {
            if (priv->second.size() != 2) malformed("bad Private DICT descriptor");
            auto bytes = from(table, offset(priv->second[1]));
            unsigned size = offset(priv->second[0]);
            if (size > bytes.size()) malformed("truncated Private DICT");
            auto dictionary = read_dict(bytes.first(size));
            if (dictionary.contains(19)) {
                Reader sub_reader(from(bytes, field(dictionary,19,0)));
                local = read_index(sub_reader);
            }
        }
    }
};

Cff::Cff(Bytes data, unsigned units, std::size_t count)
    : impl_(std::make_shared<Impl>(data, units, count)) {}
const std::vector<std::string>& Cff::names() const { return impl_->names; }
bool Cff::has_stored_names() const { return true; }
Outline Cff::outline(std::uint16_t gid) const {
    if (gid >= impl_->glyphs.size()) throw std::out_of_range("CFF glyph ID");
    return CharString(impl_->local, impl_->global, impl_->upem).read(impl_->glyphs[gid]);
}
} // namespace glyphometry::detail
