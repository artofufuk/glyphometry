#include "syllables.hpp"

#include "text.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace glyphometry::layout {
namespace {

// Builds a nondeterministic automaton from the patterns, piece by piece.
class Builder {
  public:
    static constexpr int free_step = -1, any_kind = -2;
    struct Edge {
        int kind; // or one of the above
        std::size_t to;
    };
    struct Piece {
        std::size_t start, end;
    };
    std::vector<std::vector<Edge>> nodes;

    Builder(std::initializer_list<SyllableGrammar::Name> kinds, std::initializer_list<SyllableGrammar::Pattern> parts) {
        for (const auto &k : kinds)
            kinds_[k.name] = k.kind;
        for (const auto &p : parts)
            parts_[p.name] = p.text;
    }

    Piece parse(std::string_view text) {
        const auto outer = std::exchange(text_, text);
        const auto piece = choice();
        if (!text_.empty())
            throw std::logic_error("syllable grammar: unexpected " + std::string(text_));
        text_ = outer;
        return piece;
    }

  private:
    std::map<std::string_view, int> kinds_;
    std::map<std::string_view, std::string_view> parts_;
    std::string_view text_;

    std::size_t node() {
        nodes.emplace_back();
        return nodes.size() - 1;
    }
    void join(std::size_t from, std::size_t to) { nodes[from].push_back({free_step, to}); }

    char peek() {
        while (!text_.empty() && text_.front() == ' ')
            text_.remove_prefix(1);
        return text_.empty() ? '\0' : text_.front();
    }

    Piece choice() {
        auto out = sequence();
        while (peek() == '|') {
            text_.remove_prefix(1);
            const auto other = sequence();
            join(out.start, other.start);
            join(other.end, out.end);
        }
        return out;
    }

    Piece sequence() {
        Piece out{node(), node()};
        auto last = out.start;
        for (char c = peek(); c && c != '|' && c != ')'; c = peek()) {
            const auto next = repeated();
            join(last, next.start);
            last = next.end;
        }
        join(last, out.end);
        return out;
    }

    Piece repeated() {
        const auto inner = single();
        const char mark = peek();
        if (mark != '?' && mark != '*')
            return inner;
        text_.remove_prefix(1);
        const Piece out{node(), node()};
        join(out.start, inner.start);
        join(out.start, out.end);
        join(inner.end, mark == '*' ? out.start : out.end);
        return out;
    }

    Piece single() {
        if (peek() == '(') {
            text_.remove_prefix(1);
            const auto out = choice();
            if (peek() != ')')
                throw std::logic_error("syllable grammar: missing )");
            text_.remove_prefix(1);
            return out;
        }
        std::size_t length = 0;
        while (length < text_.size() &&
               (std::isalnum(static_cast<unsigned char>(text_[length])) || text_[length] == '_'))
            ++length;
        const auto name = text_.substr(0, length);
        text_.remove_prefix(length);
        if (const auto part = parts_.find(name); part != parts_.end())
            return parse(part->second);
        const auto kind = kinds_.find(name);
        if (kind == kinds_.end() && name != "any")
            throw std::logic_error("syllable grammar: unknown name " + std::string(name));
        const Piece out{node(), node()};
        nodes[out.start].push_back({name == "any" ? any_kind : kind->second, out.end});
        return out;
    }
};

using Nodes = std::set<std::size_t>;

void follow_free_steps(const Builder &builder, Nodes &nodes) {
    std::vector<std::size_t> todo(nodes.begin(), nodes.end());
    while (!todo.empty()) {
        const auto node = todo.back();
        todo.pop_back();
        for (const auto &edge : builder.nodes[node])
            if (edge.kind == Builder::free_step && nodes.insert(edge.to).second)
                todo.push_back(edge.to);
    }
}

} // namespace

SyllableGrammar::SyllableGrammar(std::initializer_list<Name> kinds, std::initializer_list<Pattern> parts,
                                 std::initializer_list<std::string_view> syllables) {
    Builder builder(kinds, parts);
    Nodes start;
    std::map<std::size_t, std::uint8_t> ends;
    for (const auto &text : syllables) {
        const auto piece = builder.parse(text);
        start.insert(piece.start);
        ends[piece.end] = static_cast<std::uint8_t>(ends.size());
    }
    // Each set of nodes that can be reached together becomes a state.
    std::map<Nodes, std::uint16_t> numbers;
    std::vector<Nodes> todo;
    const auto number_of = [&](Nodes nodes) {
        follow_free_steps(builder, nodes);
        const auto [found, added] = numbers.emplace(std::move(nodes), static_cast<std::uint16_t>(numbers.size()));
        if (added)
            todo.push_back(found->first);
        return found->second;
    };
    (void)number_of(std::move(start));
    for (std::size_t s = 0; s < todo.size(); ++s) {
        const auto nodes = todo[s];
        State state{};
        state.accepts = no_syllable;
        for (const auto node : nodes)
            if (const auto end = ends.find(node); end != ends.end())
                state.accepts = std::min(state.accepts, end->second);
        for (std::size_t kind = 0; kind < kind_count; ++kind) {
            Nodes reached;
            for (const auto node : nodes)
                for (const auto &edge : builder.nodes[node])
                    if (edge.kind == static_cast<int>(kind) || edge.kind == Builder::any_kind)
                        reached.insert(edge.to);
            state.next[kind] = reached.empty() ? dead : number_of(std::move(reached));
        }
        states_.push_back(state);
    }
}

void SyllableGrammar::split(std::vector<Item> &items) const {
    unsigned count = 1;
    for (std::size_t start = 0; start < items.size();) {
        std::size_t end = start + 1;
        std::uint8_t type = no_syllable;
        std::uint16_t state = 0;
        for (auto i = start; i < items.size(); ++i) {
            state = states_[state].next[items[i].kind];
            if (state == dead)
                break;
            if (states_[state].accepts != no_syllable) {
                type = states_[state].accepts;
                end = i + 1;
            }
        }
        for (; start < end; ++start)
            items[start].syllable = static_cast<std::uint8_t>(count << 4 | (type & 0x0F));
        count = count == 15 ? 1 : count + 1;
    }
}

std::size_t syllable_end(const std::vector<Item> &items, std::size_t start) {
    auto end = start + 1;
    while (end < items.size() && items[end].syllable == items[start].syllable)
        ++end;
    return end;
}

void insert_dotted_circles(ShapingContext &context, unsigned broken_type, std::uint8_t kind, std::uint8_t position,
                           std::optional<std::uint8_t> after) {
    constexpr char32_t dotted_circle = 0x25CC;
    const auto glyph = context.glyph(dotted_circle);
    auto &items = context.run.items;
    const auto broken = [&](const Item &item) { return syllable_type(item) == broken_type; };
    if (!glyph || std::none_of(items.begin(), items.end(), broken))
        return;
    std::vector<Item> out;
    for (std::size_t start = 0, end; start < items.size(); start = end) {
        end = syllable_end(items, start);
        auto i = start;
        if (broken(items[start])) {
            Item circle;
            set_character(circle, dotted_circle);
            circle.glyph = *glyph;
            circle.cluster = items[start].cluster;
            circle.mask = items[start].mask;
            circle.syllable = items[start].syllable;
            circle.kind = kind;
            circle.position = position;
            context.run.classify(circle);
            while (after && i < end && items[i].kind == *after)
                out.push_back(items[i++]);
            out.push_back(circle);
        }
        out.insert(out.end(), iterator_at(items, i), iterator_at(items, end));
    }
    items = std::move(out);
}

void move_item(std::vector<Item> &items, std::size_t from, std::size_t to) {
    if (from < to)
        std::rotate(iterator_at(items, from), iterator_at(items, from + 1), iterator_at(items, to + 1));
    else
        std::rotate(iterator_at(items, to), iterator_at(items, from), iterator_at(items, from + 1));
}

} // namespace glyphometry::layout
