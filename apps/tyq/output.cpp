#include "output.hpp"

#include <openssl/rand.h>
#include <array>
#include <cerrno>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <system_error>
#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace glyphometry::tyq {
namespace {
namespace fs = std::filesystem;

fs::path staging_name(const fs::path &directory) {
    std::array<unsigned char, 16> random{};
    if (RAND_bytes(random.data(), static_cast<int>(random.size())) != 1)
        throw std::runtime_error("Cannot allocate private output name");
    std::string name = ".tyq-";
    constexpr char hex[] = "0123456789abcdef";
    for (const auto byte : random) {
        name += hex[byte >> 4];
        name += hex[byte & 15];
    }
    return directory / (name + ".tyqkey");
}

std::FILE *create(const fs::path &path) {
#if defined(_WIN32)
    return ::_wfopen(path.c_str(), L"wbx");
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        return nullptr;
    auto *file = ::fdopen(fd, "wb");
    if (!file) {
        ::close(fd);
        ::unlink(path.c_str());
    }
    return file;
#endif
}

bool sync(std::FILE *file) {
    if (std::fflush(file) != 0)
        return false;
#if defined(_WIN32)
    return ::_commit(::_fileno(file)) == 0;
#else
    return ::fsync(::fileno(file)) == 0;
#endif
}
} // namespace

void save(const fs::path &path, const void *bytes, std::size_t size) {
    const auto temporary = staging_name(path.parent_path());
    auto *file = create(temporary);
    if (!file)
        throw std::runtime_error("Cannot create output in the selected directory");
    const bool written = std::fwrite(bytes, 1, size, file) == size && sync(file);
    const bool closed = std::fclose(file) == 0;
    // Creating the second name is atomic and fails if the destination exists.
    // Never unlink the destination, even when cleanup of our private name fails.
    std::error_code result, cleanup;
    if (written && closed) {
#if defined(__APPLE__) && defined(RENAME_EXCL)
        if (::renamex_np(temporary.c_str(), path.c_str(), RENAME_EXCL) == 0)
            return;
        result = std::error_code(errno, std::generic_category());
#elif defined(_WIN32)
        if (::MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH))
            return;
        result = std::error_code(static_cast<int>(::GetLastError()), std::system_category());
#else
        fs::create_hard_link(temporary, path, result);
#endif
    }
    fs::remove(temporary, cleanup);
    if (cleanup)
        throw fs::filesystem_error("Cannot remove temporary output", temporary, cleanup);
    if (!written || !closed)
        throw std::runtime_error("Failed to write complete output");
    if (result)
        throw fs::filesystem_error("Cannot publish output at the requested path", path, result);
}
} // namespace glyphometry::tyq
