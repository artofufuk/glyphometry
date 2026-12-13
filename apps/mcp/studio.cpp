#include "design.hpp"
#include "sha256.hpp"
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <limits>
#include <random>

namespace glyphometry::mcp {
namespace {
std::string digest(std::string_view text) {
    return detail::sha256({reinterpret_cast<const std::uint8_t *>(text.data()), text.size()});
}

void checkpoint(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Design operation cancelled");
}

j::object encode_letter(const Letter &g) {
    j::array contours;
    for (const auto &c : g.outline.contours) {
        const auto &start = c.front().front();
        j::array path;
        path.push_back(j::array{start.x.convert_to<double>(), start.y.convert_to<double>()});
        for (const auto &s : c) {
            j::array command;
            for (std::size_t i = 1; i < s.size(); ++i) {
                command.emplace_back(s[i].x.convert_to<double>());
                command.emplace_back(s[i].y.convert_to<double>());
            }
            path.push_back(std::move(command));
        }
        contours.push_back(std::move(path));
    }
    return {{"codepoint", g.scalar}, {"advance", g.advance}, {"contours", std::move(contours)}};
}

j::object inventory(const FontDesign &d) {
    j::array codes;
    std::size_t segments = 0;
    for (const auto &g : d.letters) {
        codes.emplace_back(g.scalar);
        for (const auto &c : g.outline.contours)
            segments += c.size();
    }
    return {{"family", d.options.family}, {"unitsPerEm", d.options.units_per_em},
            {"postscriptName", d.options.postscript_name}, {"ascent", d.options.ascent},
            {"descent", d.options.descent}, {"tolerance", d.options.tolerance.convert_to<double>()},
            {"codepoints", std::move(codes)}, {"segments", segments}, {"anchors", d.anchors.size()},
            {"kerningPairs", d.kerning.size()}};
}

j::object changes(const FontDesign &before, const FontDesign &after) {
    j::array changed, removed;
    for (const auto &g : after.letters) {
        const auto it = std::find_if(before.letters.begin(), before.letters.end(),
                                     [&](const Letter &l) { return l.scalar == g.scalar; });
        if (it == before.letters.end() || it->advance != g.advance || it->outline.contours != g.outline.contours)
            changed.emplace_back(g.scalar);
    }
    for (const auto &g : before.letters)
        if (std::none_of(after.letters.begin(), after.letters.end(), [&](const Letter &l) { return l.scalar == g.scalar; }))
            removed.emplace_back(g.scalar);
    auto result = inventory(after);
    result["changedOutlinesOrWidths"] = std::move(changed);
    result["removed"] = std::move(removed);
    return result;
}

std::string format(const j::object &a) {
    const auto *v = a.if_contains("format");
    return v ? string(*v) : "all";
}

// Every string in this commitment is a fixed label or lowercase hex.
// Keep field order fixed. Reports and presentation text are not design files.
void add_manifest(Report &r, const std::string &project, std::uint64_t revision, const std::string &proposal,
                  const std::string &kind, const std::string &design) {
    j::array files;
    const auto add = [&](const char *file, std::size_t bytes, const char *hash) {
        check(bytes != 0, "Missing export artifact");
        files.push_back(j::object{{"name", file}, {"bytes", bytes}, {"sha256", r.fields.at(hash)}});
    };
    if (kind != "source")
        add("font.ttf", r.ttf.size(), "sha256");
    if (kind != "ttf") {
        add("project.json", r.project.size(), "projectSha256");
        add("source.ufoz", r.ufo.size(), "ufoSha256");
    }
    j::object manifest{{"schema", "glyphometry-export/1"}, {"format", kind}, {"designSha256", design},
                       {"files", std::move(files)}};
    r.fields["contentSha256"] = digest(j::serialize(manifest));
    manifest["project"] = project;
    manifest["revision"] = revision;
    manifest["proposal"] = proposal;
    r.fields["manifestSha256"] = digest(j::serialize(manifest));
    r.fields["manifest"] = std::move(manifest);
}

// Values are entire rows. An updated anchor or pair has both an old
// and a new row, including edits where the inventory counts are equal.
j::array difference(const j::array &first, const j::array &other) {
    std::set<std::string> rows;
    for (const auto &v : other)
        rows.insert(j::serialize(v));
    j::array result;
    for (const auto &v : first)
        if (!rows.contains(j::serialize(v)))
            result.push_back(v);
    return result;
}

j::object review(const FontDesign &before, const FontDesign &after) {
    auto out = changes(before, after);
    const auto left = serialize_design(before), right = serialize_design(after);
    out["before"] = inventory(before);
    out["beforeDesignSha256"] = digest(j::serialize(left));
    out["designSha256"] = digest(j::serialize(right));
    for (const auto *field : {"anchors", "kerning"}) {
        const auto &a = left.at(field).as_array(), &b = right.at(field).as_array();
        out[std::string(field) + "Diff"] = j::object{{"removed", difference(a, b)}, {"added", difference(b, a)}};
    }
    j::array advances;
    for (const auto &g : after.letters) {
        const auto it = std::find_if(before.letters.begin(), before.letters.end(),
                                     [&](const auto &l) { return l.scalar == g.scalar; });
        if (it != before.letters.end() && it->advance != g.advance)
            advances.push_back(j::object{{"codepoint", g.scalar}, {"before", it->advance}, {"after", g.advance}});
    }
    out["advanceChanges"] = std::move(advances);
    return out;
}
} // namespace

j::object serialize_design(const FontDesign &d) {
    j::array glyphs, anchors, pairs;
    for (const auto &g : d.letters)
        glyphs.push_back(encode_letter(g));
    for (const auto &a : d.anchors)
        anchors.push_back(j::object{{"codepoint", a.scalar}, {"name", a.name},
            {"x", a.position.x.convert_to<double>()}, {"y", a.position.y.convert_to<double>()}});
    for (const auto &p : d.kerning)
        pairs.push_back(j::object{{"left", p.left}, {"right", p.right}, {"adjustment", p.adjustment}});
    const auto &o = d.options;
    return {{"family", o.family}, {"postscriptName", o.postscript_name}, {"unitsPerEm", o.units_per_em},
        {"ascent", o.ascent}, {"descent", o.descent}, {"tolerance", o.tolerance.convert_to<double>()},
        {"glyphs", std::move(glyphs)}, {"anchors", std::move(anchors)}, {"kerning", std::move(pairs)}};
}

void validate_design(const FontDesign &d, std::stop_token stop) {
    checkpoint(stop);
    const auto &o = d.options;
    check(o.units_per_em >= 16 && o.tolerance <= o.units_per_em, "Invalid units or tolerance");
    validate_source(d, stop);
    check(d.letters.size() <= 256 && d.anchors.size() <= 4096 && d.kerning.size() <= 4096, "Design limit reached");
    std::size_t left = 4096;
    for (const auto &g : d.letters) {
        check(g.outline.contours.size() <= 64, "More than 64 contours per glyph");
        for (const auto &c : g.outline.contours) {
            check(!c.empty() && c.size() <= left, "Invalid contour or more than 4096 segments");
            left -= c.size();
        }
    }

    check(j::serialize(serialize_design(d)).size() <= 900000, "Source would exceed the reloadable request size");
}

Report export_design(const FontDesign &d, std::string_view kind, std::stop_token stop) {
    check(kind == "all" || kind == "source" || kind == "ttf", "Expected all, source or ttf");
    Report r;
    if (kind != "source")
        r = build(d, stop);
    if (kind != "ttf") {
        r.ufo = write_ufo(d, stop);
        r.project = j::serialize(j::object{{"name", "open_design"}, {"arguments", serialize_design(d)}}) + "\n";
        r.fields["projectSha256"] = digest(r.project);
        r.fields["ufoSha256"] = detail::sha256(r.ufo);
        r.fields["ufoSize"] = r.ufo.size();
        r.fields["anchors"] = d.anchors.size();
    }
    r.fields["kerningPairs"] = d.kerning.size();
    r.fields["glyphCount"] = d.letters.size();
    return r;
}

void Document::publish(Snapshot next, std::stop_token stop) {
    checkpoint(stop);
    if (current_) {
        undo_.push_back(current_);
        if (undo_.size() > 16)
            undo_.pop_front();
    }
    current_ = std::move(next);
    redo_.clear();
    committed_proposal_ = std::move(ticket_);
    staged_.reset();
    ticket_.clear();
    ++revision_;
}

Report Studio::call(std::string_view name, const j::object &a, std::stop_token stop) {
    checkpoint(stop);
    if (name == "list_fonts" || name == "document_font" || name == "check_join" || name == "build_font")
        return run(fonts_, name, a, stop);
    if (name == "run_recipe") {
        fields(a, {"design"}, {"edits", "format", "proof"});
        auto design = read_design(object(a.at("design")), true);
        validate_design(design, stop);
        if (auto *edits = a.if_contains("edits"))
            edit(design, array(*edits, 1, 256), fonts_, stop);
        auto out = export_design(design, format(a), stop);
        if (auto *preview = a.if_contains("proof")) {
            auto sheet = study(design, "proof_text", object(*preview), stop);
            out.png = std::move(sheet.png);
            out.svg = std::move(sheet.svg);
            out.fields["proof"] = std::move(sheet.fields);
        }
        return out;
    }
    if (name == "list_designs") {
        fields(a, {});
        j::array list;
        for (auto &[id, document] : documents_) {
            auto row = document.call("read_design", {}, stop).fields;
            row["project"] = id;
            list.push_back(std::move(row));
        }
        return {{{"designs", std::move(list)}}, {}, {}};
    }
    if (name == "open_design") {
        check(documents_.size() < 4, "Four designs are open. Export and close one first.");
        std::random_device random;
        std::string id;
        do {
            id = digest(std::to_string(random()) + "/" + std::to_string(random()) + "/" +
                        std::to_string(random()) + "/" + std::to_string(random())).substr(0, 24);
        } while (documents_.contains(id));
        Document next(fonts_, id);
        auto reply = next.call(name, a, stop);
        reply.fields["project"] = id;
        documents_.emplace(id, std::move(next));
        return reply;
    }
    const auto *key = a.if_contains("project");
    if (!key && (documents_.size() != 1 || name == "close_design" || name == "export_checked"))
        throw std::invalid_argument("Supply a project handle from open_design or list_designs");
    auto it = key ? documents_.find(string(*key)) : documents_.begin();
    check(it != documents_.end(), "Unknown project handle. Use list_designs.");
    auto args = a;
    args.erase("project");
    auto reply = it->second.call(name, args, stop);
    reply.fields["project"] = it->first;
    if (name == "close_design")
        documents_.erase(it);
    return reply;
}

Report Document::call(std::string_view name, const j::object &a, std::stop_token stop) {
    const auto expect_revision = [&] {
        const auto *r = a.if_contains("revision");
        if (!r || index(*r, std::numeric_limits<int>::max()) != revision_)
            throw WorkflowError("STALE_REVISION", "Stale or missing revision. Read the current design at revision " +
                                std::to_string(revision_));
    };
    if (name == "open_design") {
        check(!current_, "A design is already open. Export it and start another connection for a new design.");
        auto next = std::make_shared<FontDesign>(read_design(a, true));
        validate_design(*next, stop);
        publish(std::move(next), stop);
    } else {
        check(current_ != nullptr, "Open a design with open_design first");
        if (name == "close_design") {
            fields(a, {"revision"});
            expect_revision();
            return {{{"closed", true}}, {}, {}};
        }
        if (name == "preview_edits") {
            fields(a, {"revision", "edits"});
            expect_revision();
            auto next = std::make_shared<FontDesign>(*current_);
            edit(*next, array(a.at("edits"), 1, 256), fonts_, stop);
            const auto serialized = j::serialize(serialize_design(*next));
            check(serialized != j::serialize(serialize_design(*current_)), "Edits leave the design unchanged");
            auto ticket = digest(id_ + "/" + std::to_string(revision_) + "/" +
                                 std::to_string(++proposal_sequence_) + "/" + serialized);
            auto out = changes(*current_, *next);
            out["revision"] = revision_;
            out["proposal"] = ticket;
            out["editCount"] = a.at("edits").as_array().size();
            checkpoint(stop);
            staged_ = std::move(next);
            ticket_ = std::move(ticket);
            return {std::move(out), {}, {}};
        }
        if (name == "commit_edits" || name == "discard_edits") {
            fields(a, {"revision", "proposal"});
            expect_revision();
            if (!staged_ || string(a.at("proposal")) != ticket_)
                throw WorkflowError("STALE_PROPOSAL", "Unknown or superseded proposal");
            if (name == "discard_edits") {
                checkpoint(stop);
                staged_.reset();
                ticket_.clear();
                return {{{"discarded", true}, {"revision", revision_}}, {}, {}};
            }
            publish(staged_, stop);
        } else if (name == "undo_edit" || name == "redo_edit") {
            fields(a, {"revision"});
            expect_revision();
            auto &from = name == "undo_edit" ? undo_ : redo_;
            auto &to = name == "undo_edit" ? redo_ : undo_;
            check(!from.empty(), "Nothing to undo or redo");
            to.push_back(current_);
            current_ = from.back();
            from.pop_back();
            ++revision_;
            committed_proposal_.clear();
            staged_.reset();
            ticket_.clear();
        } else {
            const auto *proposal = a.if_contains("proposal");
            if (proposal && (!staged_ || string(*proposal) != ticket_))
                throw WorkflowError("STALE_PROPOSAL", "Unknown or superseded proposal");
            const auto &selected = proposal ? *staged_ : *current_;
            Report r;
            if (name == "review_edits") {
                fields(a, {"revision", "proposal"});
                expect_revision();
                r.fields = review(*current_, selected);
            } else if (name == "read_design") {
                fields(a, {}, {"proposal", "codepoints", "full"});
                r.fields = inventory(selected);
                r.fields["undo"] = undo_.size();
                r.fields["redo"] = redo_.size();
                if (staged_)
                    r.fields["pendingProposal"] = ticket_;
                if (const auto *codes = a.if_contains("codepoints")) {
                    j::array glyphs, anchors, pairs;
                    std::set<unsigned> requested;
                    for (const auto &v : array(*codes, 1, 32)) {
                        const auto cp = scalar(v);
                        check(requested.insert(cp).second, "Duplicate codepoint");
                        glyphs.push_back(encode_letter(letter(selected, cp)));
                    }
                    for (const auto &anchor : selected.anchors)
                        if (requested.contains(anchor.scalar))
                            anchors.push_back(j::object{{"codepoint", anchor.scalar}, {"name", anchor.name},
                                {"x", anchor.position.x.convert_to<double>()}, {"y", anchor.position.y.convert_to<double>()}});
                    for (const auto &pair : selected.kerning)
                        if (requested.contains(pair.left) || requested.contains(pair.right))
                            pairs.push_back(j::object{{"left", pair.left}, {"right", pair.right}, {"adjustment", pair.adjustment}});
                    r.fields["glyphs"] = std::move(glyphs);
                    r.fields["selectedAnchors"] = std::move(anchors);
                    r.fields["relatedKerning"] = std::move(pairs);
                }
                if (auto *full = a.if_contains("full")) {
                    check(full->is_bool(), "Expected boolean full");
                    if (full->as_bool())
                        r.fields["design"] = serialize_design(selected);
                }
            } else if (name == "preflight_export" || name == "export_checked" || name == "export_design") {
                const bool dry = name == "preflight_export";
                const bool checked = name == "export_checked";
                if (dry)
                    fields(a, {"revision"}, {"proposal", "format"});
                else if (checked)
                    fields(a, {"revision", "format", "expectedManifestSha256"});
                else
                    fields(a, {"revision"}, {"format", "expectedSha256", "expectedDesignSha256"});
                expect_revision();
                const auto kind = dry && !a.contains("format") ? std::string("ttf") : format(a);
                if (checked) {
                    const auto pin = string(a.at("expectedManifestSha256"));
                    check(pin.size() == 64 && pin.find_first_not_of("0123456789abcdef") == std::string::npos,
                          "Expected the lowercase SHA-256 from preflight_export");
                }
                const auto hash = digest(j::serialize(serialize_design(selected)));
                if (const auto *pin = a.if_contains("expectedDesignSha256"))
                    check(string(*pin) == hash, "Design differs from preflight");
                auto output = export_design(selected, kind, stop);
                output.fields["designSha256"] = hash;
                if (dry || checked)
                    add_manifest(output, id_, revision_ + (proposal ? 1 : 0),
                                 proposal ? ticket_ : committed_proposal_, kind, hash);
                if (checked && output.fields.at("manifestSha256") != a.at("expectedManifestSha256"))
                    throw WorkflowError("MANIFEST_MISMATCH", "Export differs from preflight. Read the project and preflight again.");
                if (const auto *pin = a.if_contains("expectedSha256"))
                    check(!output.ttf.empty() && string(*pin) == string(output.fields.at("sha256")),
                          "Expected the matching preflight TTF digest and a TTF export");
                checkpoint(stop);
                if (dry)
                    r.fields = std::move(output.fields);
                else
                    r = std::move(output);
            } else {
                auto args = a;
                args.erase("proposal");
                r = study(selected, name, args, stop);
            }
            r.fields["revision"] = revision_;
            if (proposal)
                r.fields["proposal"] = *proposal;
            return r;
        }
    }
    auto reply = inventory(*current_);
    reply["revision"] = revision_;
    return {std::move(reply), {}, {}};
}
} // namespace glyphometry::mcp
