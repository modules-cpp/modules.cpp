// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <poll.h>
#include <span>
#include <unistd.h>

export module platform.wasi.stdio;

import mm.stdio;

// A named, non-exported namespace rather than an unnamed one: Clang emits an
// interface unit's unnamed-namespace objects again in every importer, and a
// provider object must exist exactly once.
namespace platform::wasi::stdio_provider {

class WasiConsole final : public mm::stdio::Console {
public:
    [[nodiscard]] mm::stdio::Status initialize() override {
        initialized_ = true;
        return mm::stdio::Status::Ok;
    }

    // Complete or failed: the runtime offers no readiness for output, so the
    // loop runs until every byte is taken. written changes only on Ok.
    [[nodiscard]] mm::stdio::Status write(std::span<const std::byte> data,
                                           std::size_t& written) override {
        if (!initialized_) return mm::stdio::Status::NotInitialized;
        if (output_lost_) return mm::stdio::Status::TransportError;
        std::size_t progress = 0;
        while (progress < data.size()) {
            const auto count =
                ::write(STDOUT_FILENO, data.data() + progress, data.size() - progress);
            if (count > 0) {
                progress += static_cast<std::size_t>(count);
                continue;
            }
            if (count < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (count < 0 && (errno == EIO || errno == EPIPE || errno == EBADF))
                output_lost_ = true;
            return mm::stdio::Status::TransportError;
        }
        written = progress;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status read(std::span<std::byte> data,
                                          std::size_t& count) override {
        if (!initialized_) return mm::stdio::Status::NotInitialized;
        if (input_lost_) return mm::stdio::Status::TransportError;
        // An empty destination asks for nothing and cannot establish the end.
        if (data.empty()) {
            count = 0;
            return mm::stdio::Status::Ok;
        }
        if (ended_) return mm::stdio::Status::EndOfInput;
        pollfd descriptor{STDIN_FILENO, POLLIN, 0};
        int ready;
        do ready = ::poll(&descriptor, 1, 0); while (ready < 0 && errno == EINTR);
        if (ready < 0) return mm::stdio::Status::TransportError;
        if (descriptor.revents & (POLLERR | POLLNVAL)) {
            input_lost_ = true;
            return mm::stdio::Status::TransportError;
        }
        if (ready == 0 || !(descriptor.revents & (POLLIN | POLLHUP))) {
            count = 0;
            return mm::stdio::Status::Ok;
        }
        ssize_t got;
        do got = ::read(STDIN_FILENO, data.data(), data.size());
        while (got < 0 && errno == EINTR);
        if (got > 0) {
            count = static_cast<std::size_t>(got);
            return mm::stdio::Status::Ok;
        }
        if (got == 0) {
            ended_ = true;
            return mm::stdio::Status::EndOfInput;
        }
        if (errno == EAGAIN) {
            count = 0;
            return mm::stdio::Status::Ok;
        }
        if (errno == EIO || errno == EBADF) input_lost_ = true;
        return mm::stdio::Status::TransportError;
    }

    [[nodiscard]] mm::stdio::Status wait_readable(std::uint32_t timeout_ms) override {
        if (!initialized_) return mm::stdio::Status::NotInitialized;
        if (input_lost_ || ended_) return mm::stdio::Status::Ok;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(timeout_ms);
        while (true) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            pollfd descriptor{STDIN_FILENO, POLLIN, 0};
            const int ready = ::poll(&descriptor, 1,
                                     left.count() > 0 ? static_cast<int>(left.count()) : 0);
            if (ready > 0) return mm::stdio::Status::Ok;
            if (ready == 0) return mm::stdio::Status::Timeout;
            if (errno != EINTR) return mm::stdio::Status::TransportError;
        }
    }

    [[nodiscard]] mm::stdio::Status flush() override {
        if (!initialized_) return mm::stdio::Status::NotInitialized;
        return output_lost_ ? mm::stdio::Status::TransportError : mm::stdio::Status::Ok;
    }

    // A command cannot tell whether anything reads its output.
    [[nodiscard]] mm::stdio::Status connected(bool&) override {
        if (!initialized_) return mm::stdio::Status::NotInitialized;
        return mm::stdio::Status::Unsupported;
    }

private:
    bool initialized_ = false;
    bool output_lost_ = false;
    bool input_lost_ = false;
    bool ended_ = false;
};

WasiConsole console;
struct Register { Register() { mm::stdio::set_console(console); } };
const Register registered;

}  // namespace platform::wasi::stdio_provider
