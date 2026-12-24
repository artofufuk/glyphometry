#pragma once

#include "tools.hpp"
#include <glyphometry/design.hpp>
#include <glyphometry/axes.hpp>
#include <deque>
#include <memory>
#include <set>
#include <utility>

namespace glyphometry::mcp {
namespace j = boost::json;
using Fields = std::initializer_list<const char *>;
void check(bool valid, const char *message);
void fields(const j::object &, Fields required, Fields optional = {});
const j::array &array(const j::value &, std::size_t min, std::size_t max);
const j::object &object(const j::value &);
std::string string(const j::value &);
double number(const j::value &, int min, int max, int scale = 1);
unsigned index(const j::value &, int max = 65535);
unsigned scalar(const j::value &);
std::string label(unsigned cp);
const Font &lookup(const Fonts &, const j::object &);
Rational axis_value(const VariationAxis &, const j::value &);
Letter read_letter(const j::object &, unsigned upem, std::size_t &left);
FontDesign read_design(const j::object &args, bool allow_empty);
Report build(const FontDesign &, std::stop_token);
j::object serialize_design(const FontDesign &);
void validate_design(const FontDesign &, std::stop_token);
void edit(FontDesign &, const j::array &, const Fonts &, std::stop_token);
const Letter &letter(const FontDesign &, unsigned cp);
std::vector<std::uint32_t> scalars(const j::value &);
Report study(const FontDesign &, std::string_view, const j::object &, std::stop_token);
Report export_design(const FontDesign &, std::string_view, std::stop_token);
void extend_catalogue(j::array &tools);

class Document {
public:
    Document(const Fonts &fonts, std::string id) : fonts_(fonts), id_(std::move(id)) {}
    Report call(std::string_view, const j::object &, std::stop_token);

private:
    using Snapshot = std::shared_ptr<const FontDesign>;
    const Fonts &fonts_;
    std::string id_;
    Snapshot current_, staged_;
    std::deque<Snapshot> undo_, redo_;
    std::uint64_t revision_{}, proposal_sequence_{};
    std::string ticket_, committed_proposal_;

    void expect_revision(const j::object &) const;
    void expect_proposal(const j::object &) const;
    const FontDesign &proposed(const j::value &ticket) const;
    void publish(Snapshot next, std::stop_token stop);
    void drop_proposal();
    void step(std::deque<Snapshot> &from, std::deque<Snapshot> &to);
    Report summary() const;
    Report preview_edits(const j::object &, std::stop_token);
    Report inspect(std::string_view, const j::object &, std::stop_token) const;
    Report read(const FontDesign &, const j::object &) const;
    Report export_files(std::string_view, const FontDesign &, const j::object &, std::stop_token) const;
};

class Studio {
public:
    explicit Studio(const Fonts &fonts) : fonts_(fonts) {}
    Report call(std::string_view, const j::object &, std::stop_token);

private:
    const Fonts &fonts_;
    std::map<std::string, Document> documents_;
    Report run_recipe(const j::object &, std::stop_token) const;
};
}
