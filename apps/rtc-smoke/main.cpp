// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <array>
#include <cstddef>
#include <span>
#include <string_view>

import mm.rtc;
import mm.stdio;

namespace {

class Line {
public:
    void text(std::string_view value) {
        for (const char c : value)
            if (length_ < buffer_.size()) buffer_[length_++] = c;
    }
    // A decimal number, zero-padded to width.
    void number(unsigned int value, unsigned int width) {
        std::array<char, 10> digits{};
        unsigned int count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0 && count < digits.size());
        for (unsigned int pad = count; pad < width; ++pad) text("0");
        while (count > 0) {
            const char c = digits[--count];
            text(std::string_view{&c, 1});
        }
    }
    // Ok when the line was delivered, Unsupported when there is no console
    // to deliver it to, anything else when delivery failed.
    [[nodiscard]] mm::stdio::Status send() {
        auto& console = mm::stdio::selected_console();
        const auto initialized = console.initialize();
        if (initialized != mm::stdio::Status::Ok) return initialized;
        const auto bytes = std::as_bytes(std::span{buffer_.data(), length_});
        std::size_t written = 0;
        if (console.write(bytes, written) != mm::stdio::Status::Ok || written != bytes.size())
            return mm::stdio::Status::TransportError;
        return console.flush();
    }

private:
    std::array<char, 128> buffer_{};
    std::size_t length_ = 0;
};

[[nodiscard]] std::string_view name(mm::rtc::Status status) {
    switch (status) {
        case mm::rtc::Status::Ok: return "ok";
        case mm::rtc::Status::BadArgument: return "bad-argument";
        case mm::rtc::Status::Unsupported: return "unsupported";
        case mm::rtc::Status::NotInitialized: return "not-initialized";
        case mm::rtc::Status::Busy: return "busy";
        case mm::rtc::Status::Timeout: return "timeout";
        case mm::rtc::Status::TransportError: return "transport-error";
    }
    return "unknown";
}

}  // namespace

int main() {
    auto& clock = mm::rtc::selected_clock();
    Line line;
    const auto initialized = clock.initialize();
    if (initialized == mm::rtc::Status::Unsupported) {
        // No clock: nothing to check. Without a console either, as on an
        // unserved host, there is nothing to report it to, and that is fine.
        line.text("rtc: unsupported\n");
        const auto sent = line.send();
        return sent == mm::stdio::Status::Ok || sent == mm::stdio::Status::Unsupported ? 0 : 2;
    }
    mm::rtc::DateTime value;
    bool trusted = false;
    if (initialized != mm::rtc::Status::Ok || clock.read(value, trusted) != mm::rtc::Status::Ok)
        return 1;
    line.text("rtc: ");
    line.number(value.year, 4);
    line.text("-");
    line.number(value.month, 2);
    line.text("-");
    line.number(value.day, 2);
    line.text(" ");
    line.number(value.hour, 2);
    line.text(":");
    line.number(value.minute, 2);
    line.text(":");
    line.number(value.second, 2);
    line.text(" weekday ");
    line.number(value.weekday, 1);
    line.text(trusted ? " trusted yes" : " trusted no");
    line.text(" write ");
    line.text(name(clock.write(value)));
    line.text("\n");
    return line.send() == mm::stdio::Status::Ok ? 0 : 2;
}
