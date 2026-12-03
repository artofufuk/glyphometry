#include "polygon_wire.hpp"
#include <glyphometry/polygon_verifier.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace glyphometry::verification {
namespace {
using namespace internal;
constexpr std::size_t max_edges = 384, max_sections = 4096, max_event_bytes = 512 * 1024;
constexpr std::size_t max_visits = 262144;
constexpr char method[] = "critical-x-slabs/1";
struct Edge {
    Point p, q;
    unsigned side;
};
using EdgeList = std::vector<Edge>;
using Events = std::set<Rational>;

void within(bool ok, const char *message) {
    if (!ok)
        throw std::length_error(message);
}

void bounded(const Rational &x) {
    within((abs(numerator(x)) >> 128) == 0 && (denominator(x) >> 128) == 0,
           "polygon coordinate bit budget");
}

void validate(const Outline &o, std::size_t &count) {
    need(!o.frame.empty() && o.frame.size() <= 1024 && o.units_per_em > 0, "polygon frame");
    for (const auto &c : o.contours) {
        need(!c.empty(), "empty polygon contour");
        within(c.size() <= max_edges - count, "polygon edge budget");
        count += c.size();
        for (const auto &e : c) {
            need(e.size() == 2, "polygon proof requires linear segments");
            for (const auto &p : e) {
                bounded(p.x);
                bounded(p.y);
            }
        }
        for (std::size_t i = 0; i < c.size(); ++i)
            need(c[i][1] == c[(i + 1) % c.size()][0], "open polygon");
    }
}

EdgeList edges(const std::array<Outline, 2> &inputs, Events &endpoints) {
    need(inputs[0].frame == inputs[1].frame && inputs[0].units_per_em == inputs[1].units_per_em,
         "polygon frame mismatch");
    std::size_t count = 0;
    EdgeList result;
    for (unsigned side = 0; side < 2; ++side) {
        validate(inputs[side], count);
        for (const auto &c : inputs[side].contours)
            for (const auto &s : c) {
                endpoints.insert(s[0].x);
                if (s[0].x != s[1].x)
                    result.push_back({s[0], s[1], side});
            }
    }
    return result;
}

Rational height(const Edge &e, const Rational &x) {
    return ((e.q.x - x) * e.p.y + (x - e.p.x) * e.q.y) / (e.q.x - e.p.x);
}

// Encoding uses changes in the order of two affine graphs on their common
// open x interval. Endpoints of coincident spans are already vertex events.
void propose_events(const EdgeList &lines, Events &events) {
    for (std::size_t i = 0; i < lines.size(); ++i)
        for (std::size_t j = 0; j < i; ++j) {
            const auto &a = lines[i];
            const auto &b = lines[j];
            Rational l = std::max(std::min(a.p.x, a.q.x), std::min(b.p.x, b.q.x));
            Rational r = std::min(std::max(a.p.x, a.q.x), std::max(b.p.x, b.q.x));
            if (l >= r)
                continue;
            Rational dl = height(a, l) - height(b, l), dr = height(a, r) - height(b, r);
            if (dl.sign() * dr.sign() < 0)
                events.insert((r * dl - l * dr) / (dl - dr));
            within(events.size() <= max_sections, "polygon section budget");
        }
}

void bound_work(std::size_t edges, std::size_t events) {
    if (edges && events)
        within(events - 1 <= (max_visits - edges * (edges - 1) / 2) / edges, "polygon slab work budget");
}

// Replay derives event completeness independently. Two finite nonparallel
// segments meet in their relative interiors iff both determinant ratios lie
// strictly between zero and one. All other order changes are at vertices.
void check_events(const EdgeList &lines, Events &events, const json::array &submitted, Budget &budget) {
    need(submitted.size() <= max_sections, "polygon section budget");
    auto det = [](const Point &a, const Point &b) -> Rational { return a.x * b.y - a.y * b.x; };
    auto sub = [](const Point &a, const Point &b) -> Point { return {a.x - b.x, a.y - b.y}; };
    for (std::size_t i = 0; i < lines.size(); ++i)
        for (std::size_t j = i + 1; j < lines.size(); ++j) {
            budget.visit();
            const auto &a = lines[i];
            const auto &b = lines[j];
            if (std::max(a.p.x, a.q.x) <= std::min(b.p.x, b.q.x) ||
                std::max(b.p.x, b.q.x) <= std::min(a.p.x, a.q.x))
                continue;
            auto u = sub(a.q, a.p), v = sub(b.q, b.p), offset = sub(b.p, a.p);
            auto denominator = det(u, v);
            if (!denominator)
                continue;
            Rational t = det(offset, v) / denominator, s = det(offset, u) / denominator;
            if (0 < t && t < 1 && 0 < s && s < 1)
                events.insert(a.p.x + t * u.x);
            need(events.size() <= max_sections, "polygon section budget");
        }
    need(events.size() == submitted.size(), "incomplete or duplicate polygon x sections");
    std::size_t index = 0, bytes = 0;
    for (const auto &x : events) {
        const auto &token = submitted[index++].as_string();
        need(token.size() <= max_event_bytes - bytes, "polygon event byte budget");
        bytes += token.size();
        need(token == x.str(), "incorrect polygon event or order");
    }
}

// The list of nonzero occupancy transitions in increasing y uniquely
// specifies a vertical slice up to its finitely many boundary points.
using Slice = std::vector<Rational>;
std::array<Slice, 2> sections_at(const EdgeList &lines, const Rational &x, Budget &budget) {
    std::array<std::map<Rational, int>, 2> crossings;
    for (const auto &e : lines) {
        budget.visit();
        const bool forward = e.p.x < x && x < e.q.x;
        const bool backward = e.q.x < x && x < e.p.x;
        if (!forward && !backward)
            continue;
        Rational y = e.p.y + (x - e.p.x) * (e.q.y - e.p.y) / (e.q.x - e.p.x);
        crossings[e.side][y] += forward ? 1 : -1;
    }
    std::array<Slice, 2> out;
    for (unsigned i = 0; i < 2; ++i) {
        int w = 0;
        for (const auto &[y, jump] : crossings[i]) {
            const bool before = w != 0;
            w += jump;
            if ((w != 0) != before)
                out[i].push_back(y);
        }
        need(w == 0, "polygon exterior winding");
    }
    return out;
}
} // namespace

std::string encode_polygon_equality(const Inputs &inputs) {
    std::size_t count = 0;
    for (const auto *s : {&inputs.left, &inputs.right}) {
        validate(s->raw, count);
        for (const auto &t : s->transform)
            bounded(t);
    }
    Events events;
    auto lines = edges(prepare(inputs), events);
    propose_events(lines, events);
    bound_work(lines.size(), events.size());
    boost::json::array serialized;
    std::size_t bytes = 0;
    for (const auto &x : events) {
        auto text = x.str();
        within(text.size() <= max_event_bytes - bytes, "polygon event byte budget");
        bytes += text.size();
        serialized.emplace_back(std::move(text));
    }
    return wrap_evidence(inputs, "polygon-fill-v1",
                         boost::json::serialize(boost::json::object{
                             {"method", method}, {"critical_x", std::move(serialized)}}));
}

void internal::replay_polygon(const std::array<Outline, 2> &inputs, const json::value &payload,
                              Budget &budget) {
    auto &p = object(payload, {"method", "critical_x"});
    need(p.at("method") == method, "polygon replay method");
    Events events;
    auto lines = edges(inputs, events);
    check_events(lines, events, p.at("critical_x").as_array(), budget);
    bound_work(lines.size(), events.size());
    if (events.size() < 2)
        return;
    for (auto it = std::next(events.begin()); it != events.end(); ++it) {
        auto transitions = sections_at(lines, (*std::prev(it) + *it) / 2, budget);
        need(transitions[0] == transitions[1], "different polygon nonzero fill");
    }
}
} // namespace glyphometry::verification
