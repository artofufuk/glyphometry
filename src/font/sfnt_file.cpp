#include "sfnt_file.hpp"
#include "sfnt_cmap.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>

#if defined(__APPLE__) || defined(__linux__)
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace glyphometry::sfnt {
namespace {
constexpr std::size_t max_font_bytes = 128 * 1024 * 1024;

void check_size(std::size_t size) {
    if (!size || size > max_font_bytes)
        invalid("empty font or file exceeds size limit");
}

std::FILE *open_file(const std::filesystem::path &path) {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

// Keep reads on one handle. No file-backed view or caller buffer survives
// construction, even if the original file changes or disappears.
class File {
  public:
    explicit File(const std::filesystem::path &path) : file_(open_file(path), &std::fclose) {
        if (!file_)
            throw std::runtime_error("Cannot open font: " + path.string());
#if defined(__APPLE__) || defined(__linux__)
        struct stat info{};
        if (fstat(fileno(file_.get()), &info) || info.st_size <= 0 ||
            static_cast<std::uintmax_t>(info.st_size) > max_font_bytes)
            invalid("invalid font size");
        size_ = static_cast<std::size_t>(info.st_size);
#else
        if (std::fseek(file_.get(), 0, SEEK_END) != 0)
            invalid("cannot seek font");
        const auto length = std::ftell(file_.get());
        if (length <= 0 || static_cast<unsigned long>(length) > max_font_bytes)
            invalid("invalid font size");
        size_ = static_cast<std::size_t>(length);
        if (std::fseek(file_.get(), 0, SEEK_SET) != 0)
            invalid("cannot rewind font");
#endif
    }
    std::size_t size() const { return size_; }

    void read(std::size_t offset, std::span<std::uint8_t> bytes) {
        if (offset > size_ || bytes.size() > size_ - offset)
            invalid("truncated font");
        if (bytes.empty())
            return;
#if defined(__APPLE__) || defined(__linux__)
        while (!bytes.empty()) {
            const auto got = pread(fileno(file_.get()), bytes.data(), bytes.size(), static_cast<off_t>(offset));
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0)
                invalid("font read failed");
            offset += static_cast<std::size_t>(got);
            bytes = bytes.subspan(static_cast<std::size_t>(got));
        }
#else
        if (offset != position_ && std::fseek(file_.get(), static_cast<long>(offset), SEEK_SET) != 0)
            invalid("cannot seek font");
        if (std::fread(bytes.data(), 1, bytes.size(), file_.get()) != bytes.size())
            invalid("font read failed");
        position_ = offset + bytes.size();
#endif
    }

  private:
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file_;
    std::size_t size_{};
#if !defined(__APPLE__) && !defined(__linux__)
    std::size_t position_{};
#endif
};

std::uint32_t tag(std::string_view name) {
    if (name.size() != 4)
        throw std::logic_error("Expected four bytes for sfnt tag");
    std::uint32_t code = 0;
    for (unsigned char c : name)
        code = (code << 8) | c;
    return code;
}

unsigned glyph_count(Bytes maxp) {
    const auto count = maxp.u16(4);
    if (!count)
        invalid("invalid glyph count");
    return count;
}
} // namespace

Directory::Directory(Bytes header, std::size_t file_size) {
    check_size(file_size);
    const auto signature = header.u32(0);
    if (signature != 0x00010000 && signature != 0x4f54544f && signature != 0x74727565)
        invalid("expected a single uncompressed sfnt");
    const auto count = header.u16(4);
    header.require(12, 16 * count);
    records_.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto rec = 12 + i * 16;
        const TableRecord table{header.u32(rec), header.u32(rec + 8), header.u32(rec + 12)};
        if (table.offset > file_size || table.length > file_size - table.offset)
            invalid("truncated table");
        records_.push_back(table);
    }
    const auto less = [](const TableRecord &a, const TableRecord &b) { return a.tag < b.tag; };
    if (!std::is_sorted(records_.begin(), records_.end(), less))
        std::sort(records_.begin(), records_.end(), less);
    for (std::size_t i = 1; i < records_.size(); ++i)
        if (records_[i - 1].tag == records_[i].tag)
            invalid("duplicate sfnt table");
}

const TableRecord *Directory::find(std::string_view name) const {
    const auto code = tag(name);
    const auto it = std::lower_bound(records_.begin(), records_.end(), code,
                                     [](const TableRecord &r, auto value) { return r.tag < value; });
    return it != records_.end() && it->tag == code ? &*it : nullptr;
}

const TableRecord &Directory::require(std::string_view name) const {
    if (const auto *record = find(name))
        return *record;
    invalid("missing " + std::string(name));
}

std::vector<std::uint8_t> copy_font(std::span<const std::uint8_t> bytes) {
    check_size(bytes.size());
    return {bytes.begin(), bytes.end()};
}

std::vector<std::uint8_t> load_font(const std::filesystem::path &path) {
    File file(path);
    std::vector<std::uint8_t> data(file.size());
    file.read(0, data);
    return data;
}

CmapIndex coverage(Bytes font) {
    const Directory tables(font, font.size());
    const auto &maxp = tables.require("maxp");
    const auto count = glyph_count(font.slice(maxp.offset, maxp.length));
    if (const auto *cmap = tables.find("cmap"))
        return index_cmap(font.slice(cmap->offset, cmap->length), count);
    return {};
}

CmapIndex coverage(const std::filesystem::path &path) {
    File file(path);
    std::array<std::uint8_t, 12> header;
    file.read(0, header);
    const auto length = 12u + 16u * Bytes{header}.u16(4);
    if (length > file.size())
        invalid("truncated directory");
    std::vector<std::uint8_t> buffer(length);
    std::copy(header.begin(), header.end(), buffer.begin());
    file.read(12, std::span(buffer).subspan(12));
    const Directory tables({buffer}, file.size());
    const auto &maxp = tables.require("maxp");
    if (maxp.length < 6)
        invalid("truncated maxp");
    std::array<std::uint8_t, 6> prefix;
    file.read(maxp.offset, prefix);
    const auto count = glyph_count({prefix});
    if (const auto *cmap = tables.find("cmap")) {
        buffer.resize(cmap->length);
        file.read(cmap->offset, buffer);
        return index_cmap({buffer}, count);
    }
    return {};
}
} // namespace glyphometry::sfnt

namespace glyphometry {
FontCoverage::FontCoverage(const std::filesystem::path &path)
    : index_(std::make_shared<sfnt::CmapIndex>(sfnt::coverage(path))) {}

FontCoverage::FontCoverage(std::span<const std::uint8_t> bytes)
    : index_(std::make_shared<sfnt::CmapIndex>(sfnt::coverage(sfnt::Bytes{bytes}))) {}

std::optional<GlyphId> FontCoverage::glyph_id(std::uint32_t scalar) const noexcept {
    return index_->lookup(scalar);
}

std::optional<GlyphId> FontCoverage::glyph_id(std::uint32_t scalar, std::uint32_t selector) const noexcept {
    const auto it = index_->sequences.find({scalar, selector});
    if (it == index_->sequences.end())
        return std::nullopt;
    return it->second;
}
} // namespace glyphometry
