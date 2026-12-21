#include <glyphometry/font.hpp>
#include "sfnt_cmap.hpp"
#include "sfnt_file.hpp"
#include "woff2.hpp"

#include <algorithm>
#include <bit>
#include <mutex>
#include <utility>

#if defined(__APPLE__) || defined(__linux__)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace glyphometry {
namespace {
using sfnt::Bytes;
using sfnt::invalid;

constexpr std::uint32_t collection = 0x74746366;
constexpr std::uint32_t signature = 0x44534947;
constexpr std::uint32_t head = 0x68656164;

struct Selection {
    std::size_t count;
    std::size_t offset;
};

Selection select_directory(Bytes bytes, std::size_t index) {
    if (bytes.size() > sfnt::max_font_bytes)
        invalid("font exceeds size limit");
    if (bytes.u32(0) != collection) {
        if (index)
            throw std::out_of_range("Standalone font only has face zero");
        return {1, 0};
    }
    const auto version = bytes.u32(4);
    if (version != 0x10000 && version != 0x20000)
        throw Unsupported("Unsupported collection version");
    const auto count = bytes.u32(8);
    if (!count || count > (bytes.size() - 12) / 4)
        invalid("invalid collection face count");
    std::size_t header = 12 + 4 * count;
    if (version == 0x20000) {
        const auto tag = bytes.u32(header);
        const auto length = bytes.u32(header + 4);
        const auto offset = bytes.u32(header + 8);
        header += 12;
        if (tag || length || offset) {
            if (tag != signature || !length || offset < header || offset > bytes.size() ||
                length != bytes.size() - offset)
                invalid("invalid collection signature extent");
        }
    }
    if (index >= count)
        throw std::out_of_range("Face index outside collection");
    const auto offset = bytes.u32(12 + 4 * index);
    if (offset < header || (offset & 3))
        invalid("invalid collection directory offset");
    bytes.require(offset, 12);
    return {count, offset};
}

void put16(std::span<std::uint8_t> out, std::size_t pos, std::uint32_t value) {
    out[pos] = static_cast<std::uint8_t>(value >> 8);
    out[pos + 1] = static_cast<std::uint8_t>(value);
}

void put32(std::span<std::uint8_t> out, std::size_t pos, std::uint32_t value) {
    put16(out, pos, value >> 16);
    put16(out, pos + 2, value);
}

// Inputs have already been padded to whole big-endian words.
std::uint32_t checksum(std::span<const std::uint8_t> bytes) {
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < bytes.size(); i += 4)
        sum += (std::uint32_t(bytes[i]) << 24) | (std::uint32_t(bytes[i + 1]) << 16) |
               (std::uint32_t(bytes[i + 2]) << 8) | bytes[i + 3];
    return sum;
}

std::size_t padded(std::size_t length) { return (length + 3) & ~std::size_t{3}; }
} // namespace

struct FontFace::Impl {
    std::shared_ptr<const void> owner;
    Bytes bytes;
    std::size_t index;
    Selection face;
    sfnt::Directory tables;
    unsigned count, upem;
    mutable std::once_flag once;
    mutable std::shared_ptr<const sfnt::CmapIndex> cmap;

    Impl(std::shared_ptr<const void> snapshot, Bytes data, std::size_t selected)
        : owner(std::move(snapshot)), bytes(data), index(selected), face(select_directory(bytes, index)),
          tables(bytes.tail(face.offset), bytes.size()), count(required("maxp").u16(4)), upem(required("head").u16(18)) {
        if (!count || upem < 16 || upem > 16384)
            invalid("invalid glyph count or units per em");
    }

    Bytes required(std::string_view tag) const {
        const auto &record = tables.require(tag);
        return bytes.slice(record.offset, record.length);
    }
};

FontFace::FontFace(std::shared_ptr<const Impl> impl) : impl_(std::move(impl)) {}

FontFace::FontFace(const std::filesystem::path &path, std::size_t index) {
    auto owner = std::make_shared<sfnt::Snapshot>(sfnt::load_font(path));
    impl_ = std::make_shared<Impl>(owner, owner->bytes(), index);
}

FontFace::FontFace(std::span<const std::uint8_t> data, std::size_t index) {
    auto owner = std::make_shared<sfnt::Snapshot>(sfnt::copy_font(data));
    impl_ = std::make_shared<Impl>(owner, owner->bytes(), index);
}

FontFace FontFace::adopt(std::vector<std::uint8_t> &&data, std::size_t index) {
    if (sfnt::is_woff2(data))
        data = sfnt::decode_woff2(data);
    auto owner = std::make_shared<const std::vector<std::uint8_t>>(std::move(data));
    return FontFace(std::make_shared<Impl>(owner, Bytes{*owner}, index));
}

FontFace FontFace::borrow(std::span<const std::uint8_t> data, std::size_t index) {
    // A WOFF2 file holds no sfnt to borrow; the face owns the decoded copy.
    if (sfnt::is_woff2(data))
        return adopt(sfnt::decode_woff2(data), index);
    return FontFace(std::make_shared<Impl>(nullptr, Bytes{data}, index));
}

FontFace FontFace::map_immutable(const std::filesystem::path &path, std::size_t index) {
#if defined(__APPLE__) || defined(__linux__)
    struct File {
        int descriptor;
        ~File() {
            if (descriptor >= 0)
                ::close(descriptor);
        }
    } file{::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK)};
    if (file.descriptor < 0)
        throw std::runtime_error("Cannot open font: " + path.string());
    struct stat info{};
    if (::fstat(file.descriptor, &info) || !S_ISREG(info.st_mode) || info.st_size <= 0 ||
        static_cast<std::uintmax_t>(info.st_size) > sfnt::max_font_bytes)
        invalid("expected a nonempty regular font file within the size limit");
    const auto size = static_cast<std::size_t>(info.st_size);
    void *address = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file.descriptor, 0);
    if (address == MAP_FAILED)
        throw std::runtime_error("Cannot map font: " + path.string());
    auto owner = std::shared_ptr<void>(address, [size](void *p) { ::munmap(p, size); });
    const Bytes data{{static_cast<const std::uint8_t *>(address), size}};
    if (sfnt::is_woff2(data.data))
        return adopt(sfnt::decode_woff2(data.data), index);
    return FontFace(std::make_shared<Impl>(std::move(owner), data, index));
#else
    return FontFace(path, index);
#endif
}

std::size_t FontFace::face_count() const noexcept { return impl_->face.count; }
std::size_t FontFace::face_index() const noexcept { return impl_->index; }
unsigned FontFace::glyph_count() const noexcept { return impl_->count; }
unsigned FontFace::units_per_em() const noexcept { return impl_->upem; }

FontFace FontFace::select(std::size_t index) const {
    if (index == face_index())
        return *this;
    return FontFace(std::make_shared<Impl>(impl_->owner, impl_->bytes, index));
}

std::optional<std::span<const std::uint8_t>> FontFace::table(std::string_view tag) const {
    if (const auto *entry = impl_->tables.find(tag))
        return impl_->bytes.slice(entry->offset, entry->length).data;
    return std::nullopt;
}

unsigned FontFace::default_advance(GlyphId glyph) const {
    if (glyph >= glyph_count())
        throw std::out_of_range("Glyph ID is outside the font inventory");
    const unsigned metrics = impl_->required("hhea").u16(34);
    if (!metrics || metrics > glyph_count())
        invalid("hhea numberOfHMetrics");
    return impl_->required("hmtx").u16(4 * std::min<unsigned>(glyph, metrics - 1));
}

FontCoverage::FontCoverage(std::shared_ptr<const sfnt::CmapIndex> index) : index_(std::move(index)) {}

FontCoverage FontFace::coverage() const {
    std::call_once(impl_->once, [this] {
        const auto view = table("cmap");
        impl_->cmap = std::make_shared<sfnt::CmapIndex>(
            view ? sfnt::index_cmap(Bytes{*view}, glyph_count()) : sfnt::CmapIndex{});
    });
    return FontCoverage(impl_->cmap);
}

namespace {
struct LocaEnd {
    bool wide;
    std::uint32_t length;
};

// Copy each table independently. A signature cannot authenticate a
// subset of a collection or a reconstructed directory.
std::vector<std::uint8_t> repack(Bytes bytes, std::size_t directory, const sfnt::Directory &tables,
                                std::optional<LocaEnd> end = {}) {
    const auto records = tables.records();
    const auto count = static_cast<unsigned>(records.size() - tables.contains("DSIG"));
    if (count > 4095)
        throw Unsupported("Too many tables for standalone sfnt search fields");
    const std::size_t header = 12 + count * 16;
    std::size_t size = header;
    for (const auto &record : records) {
        if (record.tag == signature)
            continue;
        if (padded(record.length) > sfnt::max_font_bytes - size)
            throw Unsupported("Extracted face exceeds size limit");
        size += padded(record.length);
    }

    std::vector<std::uint8_t> out(size);
    const auto search = std::bit_floor(count);
    put32(out, 0, bytes.u32(directory));
    put16(out, 4, count);
    put16(out, 6, 16 * search);
    put16(out, 8, std::bit_width(search) - 1);
    put16(out, 10, 16 * (count - search));
    std::size_t offset = header, dir = 12, adjustment = 0;
    std::uint32_t sum = 0;
    for (const auto &record : records) {
        if (record.tag == signature)
            continue;
        const auto source = bytes.slice(record.offset, record.length).data;
        std::copy(source.begin(), source.end(), out.begin() + offset);
        if (record.tag == head) {
            if (source.size() < 12)
                invalid("truncated head");
            adjustment = offset + 8;
            put32(out, adjustment, 0);
        } else if (end && record.tag == 0x6c6f6361) { // loca
            if (end->wide)
                put32(out, offset + source.size() - 4, end->length);
            else
                put16(out, offset + source.size() - 2, end->length / 2);
        }
        const auto check = checksum(std::span(out).subspan(offset, padded(source.size())));
        put32(out, dir, record.tag);
        put32(out, dir + 4, check);
        put32(out, dir + 8, static_cast<std::uint32_t>(offset));
        put32(out, dir + 12, record.length);
        dir += 16;
        offset += padded(source.size());
        sum += check;
    }
    put32(out, adjustment, 0xb1b0afbau - sum - checksum(std::span(out).first(header)));
    return out;
}
} // namespace

std::vector<std::uint8_t> FontFace::standalone() const {
    if (!impl_->face.offset)
        return {impl_->bytes.data.begin(), impl_->bytes.data.end()};
    return repack(impl_->bytes, impl_->face.offset, impl_->tables);
}

std::vector<std::uint8_t> sfnt::normalize_woff2(std::vector<std::uint8_t> decoded) {
    const Bytes bytes{decoded};
    if (bytes.size() > max_font_bytes || bytes.u32(0) == collection)
        invalid("expected a single decoded face");
    const Directory tables(bytes, bytes.size());
    const auto *glyf = tables.find("glyf");
    if (!glyf)
        return decoded;
    const auto table = [&](std::string_view name) {
        const auto &entry = tables.require(name);
        return bytes.slice(entry.offset, entry.length);
    };
    const auto format = table("head").u16(50);
    const auto count = table("maxp").u16(4);
    if (format > 1 || !count)
        invalid("invalid decoded loca format or glyph count");
    const bool wide = format == 1;
    const auto loca = table("loca");
    const auto pos = count * (wide ? 4u : 2u);
    const auto last = wide ? loca.u32(pos) : 2u * loca.u16(pos);
    const GlyphOffsets starts(loca, count, wide, glyf->length);
    if (last >= starts[count - 1] && last <= glyf->length)
        return decoded;

    // Some WOFF2 decoders wrote the absolute end of glyf to the final
    // entry. Short loca stores the low 16 bits of a word offset. Only
    // correct this exact layout, after checking every glyph start.
    const auto absolute = glyf->offset + glyf->length;
    if (loca.size() != pos + (wide ? 4u : 2u) || tables.require("loca").offset != absolute ||
        last != (wide ? absolute : absolute & 0x1ffffu) ||
        (!wide && ((absolute & 1) || glyf->length > 0x1fffeu || (glyf->length & 1))))
        invalid("invalid decoded loca end");
    return repack(bytes, 0, tables, LocaEnd{wide, glyf->length});
}

const sfnt::Directory &FontFace::directory() const noexcept { return impl_->tables; }

std::span<const std::uint8_t> FontFace::single_bytes() const {
    if (impl_->face.offset)
        throw Unsupported("Use FontFace::font() to extract a collection face");
    return impl_->bytes.data;
}

Font FontFace::font() const {
    if (!impl_->face.offset)
        return Font(impl_->bytes.data);
    return Font(standalone());
}

} // namespace glyphometry
