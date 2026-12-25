#include <glyphometry/subset.hpp>

#include "../shaping/unicode_data.hpp"
#include "axes.hpp"
#include "cff_subset.hpp"
#include "cmap_writer.hpp"
#include "color_tables.hpp"
#include "glyph_closure.hpp"
#include "hvar.hpp"
#include "sfnt_build.hpp"
#include "sfnt_cmap.hpp"
#include "sfnt_file.hpp"
#include "table_writer.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace glyphometry {
namespace {

using detail::GlyphPlan;
using detail::TableWriter;
using sfnt::Bytes;
using Table = std::vector<std::uint8_t>;

void put_u16(Table &table, std::size_t at, std::uint32_t value) {
    Bytes{table}.require(at, 2);
    table[at] = static_cast<std::uint8_t>(value >> 8);
    table[at + 1] = static_cast<std::uint8_t>(value);
}

// Characters that a shaper may take this one apart into.
std::vector<char32_t> related(char32_t character) {
    switch (character) {
    case 0x0E33: return {0x0E4D, 0x0E32}; // sara am of Thai and of Lao
    case 0x0EB3: return {0x0ECD, 0x0EB2};
    case 0x2011: return {0x2010}; // the hyphen that does not break
    case 0x17BE: case 0x17BF: case 0x17C0: case 0x17C4: case 0x17C5: return {0x17C1}; // vowels in two parts
    default:
        if (const auto parts = unicode::decompose(character))
            return parts->second ? std::vector{parts->first, parts->second} : std::vector{parts->first};
        return {};
    }
}

void add_related(std::vector<char32_t> &characters, const sfnt::CmapIndex &index) {
    const auto add = [&](char32_t c) {
        if (index.lookup(c))
            characters.push_back(c);
    };
    const auto given = characters;
    for (const auto mark : given)
        if (unicode::properties(mark).combining_class)
            for (const auto base : given)
                if (const auto whole = unicode::compose(base, mark))
                    add(*whole);
    // Hangul syllables stay whole, as fonts for them have a glyph for each.
    for (std::size_t i = 0; i < characters.size(); ++i)
        if (const auto c = characters[i]; c < 0xAC00 || c > 0xD7A3)
            for (const auto part : related(c))
                add(part);
}

class Subsetter {
  public:
    Subsetter(const FontFace &face, const SubsetOptions &options)
        : options_(options), source_(face.standalone()), directory_({source_}, source_.size()),
          count_(face.glyph_count()), upem_(face.units_per_em()) {
        if (const auto fvar = find("fvar"))
            axes_ = static_cast<unsigned>(sfnt::read_axes(*fvar).axes().size());
        choose_glyphs();
    }

    FontSubset write() {
        write_outlines();
        write_metrics();
        write_maximum();
        write_names();
        put("cmap", write_cmap(characters_, sequences_));
        if (const auto os2 = find("OS/2")) {
            auto table = copy(*os2);
            const auto character = [](std::uint32_t c) { return std::min<std::uint32_t>(c, 0xFFFF); };
            put_u16(table, 64, characters_.empty() ? 0 : character(characters_.front().character));
            put_u16(table, 66, characters_.empty() ? 0 : character(characters_.back().character));
            put("OS/2", std::move(table));
        }
        if (compact())
            write_advance_variations();
        else
            write_pictures();
        copy_others();

        std::vector<sfnt::TableBytes> tables;
        for (const auto &[tag, table] : tables_) {
            std::uint32_t number = 0;
            for (const char c : tag)
                number = number << 8 | static_cast<unsigned char>(c);
            tables.push_back({number, table});
        }
        FontSubset out{sfnt::build_sfnt(Bytes{source_}.u32(0), std::move(tables)), {}};
        for (unsigned glyph = 0; glyph < count_; ++glyph)
            if (kept_[glyph])
                out.glyphs.push_back(static_cast<GlyphId>(glyph));
        return out;
    }

  private:
    bool compact() const { return options_.numbering == SubsetOptions::Numbering::compact; }
    static Table copy(Bytes table) { return {table.data.begin(), table.data.end()}; }

    std::optional<Bytes> find(std::string_view tag) const {
        const auto *record = directory_.find(tag);
        return record ? std::optional(Bytes{source_}.slice(record->offset, record->length)) : std::nullopt;
    }
    Bytes table(std::string_view tag) const {
        const auto found = find(tag);
        if (!found)
            sfnt::invalid("missing " + std::string(tag));
        return *found;
    }
    void put(const std::string &tag, Table table) { tables_[tag] = std::move(table); }

    void choose_glyphs() {
        kept_.resize(count_);
        kept_[0] = true;
        for (const auto glyph : options_.glyphs) {
            if (glyph >= count_)
                throw std::invalid_argument("glyph " + std::to_string(glyph) + " is not in the font");
            kept_[glyph] = true;
        }
        const auto index = find("cmap") ? sfnt::index_cmap(table("cmap"), count_) : sfnt::CmapIndex{};
        auto characters = options_.characters;
        if (!compact())
            add_related(characters, index);
        std::sort(characters.begin(), characters.end());
        characters.erase(std::unique(characters.begin(), characters.end()), characters.end());
        std::map<std::uint32_t, std::uint32_t> mapped;
        for (const auto character : characters) {
            const auto glyph = index.lookup(character);
            const bool selects = std::any_of(index.sequences.begin(), index.sequences.end(),
                                             [&](const auto &entry) { return entry.first.second == character; });
            if (!glyph && !selects)
                throw std::invalid_argument("character " + std::to_string(std::uint32_t{character}) +
                                            " is not in the font");
            if (glyph) {
                mapped[character] = *glyph;
                kept_[*glyph] = true;
            }
        }
        // A variation sequence stays when both of its characters do.
        for (const auto &[sequence, glyph] : index.sequences)
            if (mapped.contains(sequence.first) &&
                std::binary_search(characters.begin(), characters.end(), char32_t{sequence.second})) {
                sequences_.push_back({sequence.first, sequence.second, glyph});
                kept_[glyph] = true;
            }
        if (options_.follow_substitutions && !compact())
            if (const auto gsub = find("GSUB"))
                sfnt::add_substitutes(*gsub, kept_);
        if (!compact())
            if (const auto colr = find("COLR"))
                sfnt::add_color_layers(*colr, kept_);
        if (const auto glyf = find("glyf")) {
            offsets_ = sfnt::GlyphOffsets(table("loca"), std::size_t{count_} + 1, table("head").u16(50) != 0,
                                          glyf->size());
            sfnt::add_components(*glyf, offsets_, kept_);
        }

        new_ids_.resize(count_);
        for (unsigned glyph = 0; glyph < count_; ++glyph) {
            new_ids_[glyph] = compact() ? static_cast<std::uint32_t>(plan_.size()) : glyph;
            if (kept_[glyph])
                plan_.sources.push_back(glyph);
            else if (!compact())
                plan_.sources.push_back(GlyphPlan::empty);
        }
        for (const auto &[character, glyph] : mapped)
            characters_.push_back({character, new_ids_[glyph]});
        for (auto &sequence : sequences_)
            sequence.glyph = new_ids_[sequence.glyph];
        std::sort(sequences_.begin(), sequences_.end(), [](const auto &a, const auto &b) {
            return std::pair(a.selector, a.character) < std::pair(b.selector, b.character);
        });
    }

    void write_outlines() {
        auto head = copy(table("head"));
        if (const auto glyf = find("glyf")) {
            TableWriter data, loca;
            for (const auto source : plan_.sources) {
                loca.u32(data.size());
                if (source == GlyphPlan::empty)
                    continue;
                auto glyph = copy(glyf->slice(offsets_[source], offsets_[source + 1] - offsets_[source]));
                if (compact())
                    for (const auto field : sfnt::component_fields({glyph}))
                        put_u16(glyph, field, new_ids_.at(Bytes{glyph}.u16(field)));
                data.bytes(glyph);
                while (data.size() % 4)
                    data.u8(0);
            }
            loca.u32(data.size());
            const bool wide = data.size() > 2 * 0xFFFF;
            put_u16(head, 50, wide);
            auto places = loca.take();
            if (!wide) {
                TableWriter half;
                for (std::size_t at = 0; at < places.size(); at += 4)
                    half.u16(Bytes{places}.u32(at) / 2);
                places = half.take();
            }
            // A table without bytes counts as a missing one.
            if (!data.size())
                data.u8(0);
            put("glyf", data.take());
            put("loca", std::move(places));
            if (const auto gvar = find("gvar"))
                put("gvar", write_gvar(*gvar));
        } else if (const auto cff = find("CFF ")) {
            put("CFF ", detail::subset_cff(*cff, plan_, upem_, count_));
        } else if (const auto cff2 = find("CFF2")) {
            put("CFF2", detail::subset_cff2(*cff2, plan_, upem_, count_, axes_));
        }
        put("head", std::move(head));
    }

    Table write_gvar(Bytes gvar) const {
        const unsigned shared = gvar.u16(6);
        const std::size_t shared_at = gvar.u32(8), data_at = gvar.u32(16);
        if (gvar.u16(12) != count_)
            sfnt::invalid("gvar glyph count");
        const auto data = gvar.tail(data_at);
        const sfnt::GlyphOffsets offsets(gvar.tail(20), std::size_t{count_} + 1, gvar.u16(14) & 1, data.size());
        const auto tuples = gvar.slice(shared_at, std::size_t{2} * shared * gvar.u16(4));
        TableWriter out, deltas;
        const std::size_t list = 20 + 4 * (plan_.size() + 1);
        out.bytes(gvar.slice(0, 8).data);
        out.u32(list);
        out.u16(plan_.size());
        out.u16(1); // 32-bit offsets
        out.u32(list + tuples.size());
        for (const auto source : plan_.sources) {
            out.u32(deltas.size());
            if (source != GlyphPlan::empty)
                deltas.bytes(data.slice(offsets[source], offsets[source + 1] - offsets[source]).data);
        }
        out.u32(deltas.size());
        out.bytes(tuples.data);
        out.bytes(deltas.take());
        return out.take();
    }

    // hhea with hmtx, or vhea with vmtx.
    void write_metrics() {
        for (const auto &[header, metrics] : {std::pair{"hhea", "hmtx"}, std::pair{"vhea", "vmtx"}}) {
            const auto head = find(header), stored = find(metrics);
            if (!head || !stored)
                continue;
            const std::size_t full = head->u16(34);
            if (!full || full > count_)
                sfnt::invalid(std::string(header) + " metric count");
            TableWriter out;
            std::size_t written = 0;
            for (std::size_t i = 0; i < plan_.size(); ++i) {
                const std::size_t glyph = compact() ? plan_.sources[i] : i;
                const bool empty = plan_.sources[i] == GlyphPlan::empty;
                if (compact() || glyph < full) {
                    // The glyphs that follow share the last advance.
                    const bool shared = !compact() && glyph == full - 1 && full < count_;
                    out.u16(empty && !shared ? 0 : stored->u16(4 * std::min(glyph, full - 1)));
                    ++written;
                }
                out.u16(empty ? 0 : stored->u16(glyph < full ? 4 * glyph + 2 : 2 * (full + glyph)));
            }
            auto table = copy(*head);
            put_u16(table, 34, static_cast<std::uint32_t>(written));
            put(header, std::move(table));
            put(metrics, out.take());
        }
    }

    void write_maximum() {
        auto table = copy(this->table("maxp"));
        put_u16(table, 4, static_cast<std::uint32_t>(plan_.size()));
        put("maxp", std::move(table));
    }

    void write_names() {
        const auto post = find("post");
        if (!post)
            return;
        TableWriter out;
        const bool named = options_.glyph_names && post->u32(0) != 0x00030000;
        if (named && !compact()) {
            put("post", copy(*post));
            return;
        }
        out.u32(named ? 0x00020000 : 0x00030000);
        out.bytes(post->slice(4, 28).data);
        if (named) {
            const auto names = Font(std::span<const std::uint8_t>(source_)).names();
            constexpr unsigned standard = 258;
            out.u16(plan_.size());
            for (unsigned i = 0; i < plan_.size(); ++i)
                out.u16(standard + i);
            for (const auto source : plan_.sources) {
                const auto &name = names.at(source);
                out.u8(name.size());
                out.bytes({reinterpret_cast<const std::uint8_t *>(name.data()), name.size()});
            }
        }
        put("post", out.take());
    }

    // HVAR goes by glyph, so it gets a map from the new numbers.
    void write_advance_variations() {
        const auto hvar = find("HVAR");
        if (!hvar || !axes_)
            return;
        const sfnt::Hvar read(*hvar, axes_);
        std::size_t size = 0;
        for (const auto &range : read.store().ranges())
            size = std::max(size, range.second);
        TableWriter out;
        constexpr std::size_t header = 20;
        out.u32(0x00010000);
        out.u32(header + 4 + 4 * plan_.size());
        out.u32(header);
        out.u32(0);
        out.u32(0);
        out.u8(0);
        out.u8(0x3F); // four bytes for an entry, 16 bits of them for the inner index
        out.u16(plan_.size());
        for (const auto source : plan_.sources) {
            const auto index = read.index(source);
            out.u16(index.outer);
            out.u16(index.inner);
        }
        out.bytes(hvar->slice(hvar->u32(4), size).data);
        put("HVAR", out.take());
    }

    void write_pictures() {
        const auto index = find("CBLC"), data = find("CBDT");
        if (index && data) {
            auto [locations, pictures] = sfnt::Pictures(*index, *data, count_).subset_bitmaps(kept_);
            put("CBLC", std::move(locations));
            put("CBDT", std::move(pictures));
        }
        if (const auto sbix = find("sbix"))
            put("sbix", sfnt::Pictures(*sbix, count_).subset_sbix(kept_));
        if (const auto svg = find("SVG "))
            if (auto documents = sfnt::SvgDocuments(*svg, count_).subset(kept_); !documents.empty())
                put("SVG ", std::move(documents));
    }

    void copy_others() {
        // Tables that do not go by glyph, or go by glyphs with their old numbers.
        constexpr std::string_view always[] = {"MVAR", "STAT", "avar", "cvar", "cvt ", "fpgm",
                                               "fvar", "gasp", "name", "prep"};
        // A signature no longer holds, and the others only help with hinted
        // advances and black and white bitmaps.
        constexpr std::string_view never[] = {"DSIG", "EBDT", "EBLC", "EBSC", "LTSH", "SVG ", "VDMX", "hdmx"};
        const auto among = [](const auto &list, std::string_view tag) {
            return std::find(std::begin(list), std::end(list), tag) != std::end(list);
        };
        for (const auto &record : directory_.records()) {
            std::string tag;
            for (int shift = 24; shift >= 0; shift -= 8)
                tag += static_cast<char>(record.tag >> shift & 0xFF);
            if (tables_.contains(tag) || (compact() ? !among(always, tag) : among(never, tag)))
                continue;
            put(tag, copy(Bytes{source_}.slice(record.offset, record.length)));
        }
    }

    const SubsetOptions &options_;
    std::vector<std::uint8_t> source_;
    sfnt::Directory directory_;
    unsigned count_, upem_, axes_ = 0;
    sfnt::GlyphOffsets offsets_;
    std::vector<bool> kept_;
    std::vector<std::uint32_t> new_ids_; // by old id
    GlyphPlan plan_;
    std::vector<detail::CharacterMapping> characters_;
    std::vector<detail::SequenceMapping> sequences_;
    std::map<std::string, Table> tables_;
};

} // namespace

FontSubset subset_font(const FontFace &face, const SubsetOptions &options) {
    return Subsetter(face, options).write();
}

} // namespace glyphometry
