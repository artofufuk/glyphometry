#pragma once

#include <glyphometry/verifier.hpp>
#include <boost/json.hpp>
#include <chrono>
#include <initializer_list>
#include <stdexcept>

namespace glyphometry::verification::internal {
namespace json = boost::json;
struct Budget {
    const VerifyLimits& limits;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::size_t visits{};
    void poll() const;
    void visit();
};

void need(bool ok, const char* message);
const json::object& object(const json::value& v, std::initializer_list<const char*> keys);
const json::array& array(const json::value& v, std::size_t size);
std::size_t index(const json::value& v, std::size_t maximum);
std::string string(const json::value& v);
Rational rational(const json::value& v, Budget& budget);
json::value point_value(const Point& p);
Point point(const json::value& v, Budget& budget);
json::value parse(std::string_view source, Budget& budget);
void replay_representation(const std::array<Outline, 2>& inputs, const json::value& proof, Budget& budget);
void replay_difference(const std::array<Outline, 2>& inputs, const json::value& proof, Budget& budget);
void replay_motion(const std::array<Outline, 2>& inputs, const json::value& proof, Budget& budget);
void replay_motion_weights(const std::array<Outline, 2>& inputs, const json::value& proof, Budget& budget);
}
