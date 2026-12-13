#include "password.hpp"

#include <openssl/crypto.h>
#include <cerrno>
#include <cstdio>
#include <stdexcept>
#if defined(_WIN32)
#include <io.h>
#include <openssl/ui.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace glyphometry::tyq {
namespace {
void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

#if !defined(_WIN32)
// The CLI owns stdin during the prompt. Read control keys as data so a
// keyboard interrupt unwinds the guard before the process exits.
class HiddenInput {
public:
    HiddenInput() {
        require(::tcgetattr(STDIN_FILENO, &saved_) == 0, "Cannot inspect terminal settings");
        auto mode = saved_;
        mode.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
        mode.c_cc[VMIN] = 1;
        mode.c_cc[VTIME] = 0;
        require(::tcsetattr(STDIN_FILENO, TCSAFLUSH, &mode) == 0, "Cannot disable terminal echo");
    }
    HiddenInput(const HiddenInput &) = delete;
    HiddenInput &operator=(const HiddenInput &) = delete;
    ~HiddenInput() {
        while (::tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_) < 0 && errno == EINTR) {}
        std::fputc('\n', stderr);
    }
private:
    termios saved_{};
};
#endif
} // namespace

Password::~Password() { OPENSSL_cleanse(buffer_.data(), buffer_.size()); }

std::string_view Password::line(bool interactive) {
    std::size_t n = 0;
    for (;;) {
#if defined(_WIN32)
        const auto count = ::_read(::_fileno(stdin), &buffer_[n], 1);
#else
        const auto count = ::read(STDIN_FILENO, &buffer_[n], 1);
#endif
        if (count < 0 && errno == EINTR)
            continue;
        require(count >= 0 && (count || !interactive), "Incomplete password input");
        if (!count)
            break;
        const char ch = buffer_[n];
        if (ch == '\n' || (interactive && ch == '\r')) {
            if (!interactive && n && buffer_[n - 1] == '\r')
                --n;
            break;
        }
        if (interactive && (ch == '\b' || ch == 127)) {
            // Delete a complete UTF-8 character, including continuation bytes.
            if (n) {
                --n;
                while (n && (static_cast<unsigned char>(buffer_[n]) & 0xc0u) == 0x80u)
                    --n;
            }
            continue;
        }
        if (interactive && ch == 21) { // Ctrl-U
            n = 0;
            continue;
        }
        require(!interactive || static_cast<unsigned char>(ch) >= 32, "Password entry cancelled");
        require(++n < buffer_.size(), "Password too long");
    }
    return {buffer_.data(), n};
}

std::string_view Password::read(bool from_pipe, bool confirm, KeyRole role) {
#if defined(_WIN32)
    const bool terminal = ::_isatty(::_fileno(stdin)) != 0;
#else
    const bool terminal = ::isatty(STDIN_FILENO) != 0;
#endif
    require(from_pipe != terminal, "Use --password-stdin only for redirected input");
    std::string_view pass;
    if (from_pipe) {
        pass = line(false);
    } else {
        Password second;
        const char *prompt = role == KeyRole::recipient ? "Local recipient key password: " :
                             role == KeyRole::authority ? "Local approval key password: " : "Local signing key password: ";
#if defined(_WIN32)
        require(UI_UTIL_read_pw(buffer_.data(), second.buffer_.data(), static_cast<int>(buffer_.size()),
                                prompt, confirm) == 0, "Password entry failed");
        pass = buffer_.data();
#else
        const HiddenInput hidden;
        std::fputs(prompt, stderr);
        pass = line(true);
        if (confirm) {
            std::fputs("\nConfirm password: ", stderr);
            const auto again = second.line(true);
            require(pass.size() == again.size() && CRYPTO_memcmp(pass.data(), again.data(), pass.size()) == 0,
                    "Passwords do not match");
        }
#endif
    }
    require(pass.size() >= 12 && pass.size() <= 1024 && pass.find('\0') == pass.npos,
            "Use a password of 12 to 1024 bytes without NUL");
    return pass;
}
} // namespace glyphometry::tyq
