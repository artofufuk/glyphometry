#include "sfnt_file.hpp"
#include "sfnt_cmap.hpp"
#include "woff2.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>

#if defined(__APPLE__) || defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace glyphometry::sfnt {
namespace {
void check_size(std::size_t size) {
    if (!size || size > max_font_bytes)
        invalid("empty font or file exceeds size limit");
}

#if defined(__APPLE__) || defined(__linux__)
// Opening a FIFO must not block before the regular-file check.
struct Descriptor {
    int fd;
    explicit Descriptor(const std::filesystem::path &path)
        : fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK)) {}
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    ~Descriptor() {
        if (fd >= 0)
            ::close(fd);
    }
};
#else
std::FILE *open_file(const std::filesystem::path &path) {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}
#endif

// Keep reads on one handle. No file-backed view or caller buffer survives
// construction, even if the original file changes or disappears.
class File {
  public:
#if defined(__APPLE__) || defined(__linux__)
    explicit File(const std::filesystem::path &path) : file_(path) {
        if (file_.fd < 0)
            throw std::runtime_error("Cannot open font: " + path.string());
        struct stat info{};
        if (::fstat(file_.fd, &info) || !S_ISREG(info.st_mode) || info.st_size <= 0 ||
            static_cast<std::uintmax_t>(info.st_size) > max_font_bytes)
            invalid("invalid font size or file type");
        size_ = static_cast<std::size_t>(info.st_size);
#else
    explicit File(const std::filesystem::path &path) : file_(open_file(path), &std::fclose) {
        if (!file_)
            throw std::runtime_error("Cannot open font: " + path.string());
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
            const auto got = ::pread(file_.fd, bytes.data(), bytes.size(), static_cast<off_t>(offset));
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
    std::size_t size_{};
#if defined(__APPLE__) || defined(__linux__)
    Descriptor file_;
#else
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file_;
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
    count_ = header.u16(4);
    const auto directory = header.slice(12, 16 * count_).data;
    if (count_ > local_.size())
        large_ = std::make_unique_for_overwrite<TableRecord[]>(count_);
    auto *records = large_ ? large_.get() : local_.data();
    bool ordered = true;
    const auto read = [](const std::uint8_t *v) {
        return (std::uint32_t(v[0]) << 24) | (std::uint32_t(v[1]) << 16) |
               (std::uint32_t(v[2]) << 8) | v[3];
    };
    for (std::size_t i = 0; i < count_; ++i) {
        const auto *rec = directory.data() + i * 16;
        const TableRecord table{read(rec), read(rec + 8), read(rec + 12)};
        if (table.offset > file_size || table.length > file_size - table.offset)
            invalid("truncated table");
        if (i && records[i - 1].tag >= table.tag)
            ordered = false;
        records[i] = table;
    }
    if (ordered)
        return;
    std::sort(records, records + count_, [](const auto &a, const auto &b) { return a.tag < b.tag; });
    for (std::size_t i = 1; i < count_; ++i)
        if (records[i - 1].tag == records[i].tag)
            invalid("duplicate sfnt table");
}

const TableRecord *Directory::find(std::string_view name) const {
    const auto code = tag(name);
    const auto entries = records();
    const auto it = std::lower_bound(entries.begin(), entries.end(), code,
                                     [](const TableRecord &r, auto value) { return r.tag < value; });
    return it != entries.end() && it->tag == code ? &*it : nullptr;
}

const TableRecord &Directory::require(std::string_view name) const {
    if (const auto *record = find(name))
        return *record;
    invalid("missing " + std::string(name));
}

namespace {
Snapshot snapshot(const std::vector<std::uint8_t> &font) {
    check_size(font.size());
    auto data = std::make_unique_for_overwrite<std::uint8_t[]>(font.size());
    std::copy(font.begin(), font.end(), data.get());
    return {std::move(data), font.size()};
}
} // namespace

Snapshot copy_font(std::span<const std::uint8_t> bytes) {
    check_size(bytes.size());
    if (is_woff2(bytes))
        return snapshot(decode_woff2(bytes));
    auto data = std::make_unique_for_overwrite<std::uint8_t[]>(bytes.size());
    std::copy(bytes.begin(), bytes.end(), data.get());
    return {std::move(data), bytes.size()};
}

Snapshot load_font(const std::filesystem::path &path) {
    File file(path);
    auto data = std::make_unique_for_overwrite<std::uint8_t[]>(file.size());
    file.read(0, {data.get(), file.size()});
    if (is_woff2({data.get(), file.size()}))
        return snapshot(decode_woff2({data.get(), file.size()}));
    return {std::move(data), file.size()};
}

CmapIndex coverage(Bytes font) {
    if (is_woff2(font.data)) {
        const auto decoded = decode_woff2(font.data);
        return coverage(Bytes{decoded});
    }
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
    if (is_woff2(header)) {
        const auto font = load_font(path);
        return coverage(font.bytes());
    }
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
