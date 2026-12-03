// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string_view>

module basic.console;

// The bodies live here. Every escape is emitted through mm.stdio's
// selected_console(), after flushing basic::stdio::out (spec 23.4), so
// mixed basic.stdio and basic.console output has an observable order.

namespace basic {

namespace {

// SGR codes for the eight colours (0-7); default_colour is 0.
int colour_sgr(int colour) {
    switch (colour) {
        case basic::console::black: return 30;
        case basic::console::red: return 31;
        case basic::console::green: return 32;
        case basic::console::yellow: return 33;
        case basic::console::blue: return 34;
        case basic::console::magenta: return 35;
        case basic::console::cyan: return 36;
        case basic::console::white: return 37;
        case basic::console::default_colour: return 0;
    }
    return -1;
}

bool in_range(int value, int lo, int hi) {
    return value >= lo && value <= hi;
}

// Spec 23.4: flush basic::stdio::out before every console write, and emit
// through mm.stdio's selected_console(); reports basic::Status.
basic::Status emit(std::string_view text) {
    const auto flush_status = basic::stdio::out.flush();
    if (!flush_status.ok()) {
        return flush_status;
    }
    auto& console = mm::stdio::selected_console();
    const std::span<const std::byte> bytes{
        reinterpret_cast<const std::byte*>(text.data()), text.size()};
    std::size_t written = 0;
    const auto status = console.write(bytes, written);
    if (status != mm::stdio::Status::Ok) {
        return status == mm::stdio::Status::NotInitialized
                   ? basic::Status(basic::StatusCode::unsupported)
                   : basic::Status(basic::StatusCode::io_error);
    }
    // A short write delivered fewer bytes than asked for: an output
    // failure, not a success.
    if (written != text.size()) {
        return basic::Status(basic::StatusCode::io_error);
    }
    return basic::success();
}

}  // namespace

// ---------------------------------------------------------------------------
// Console
// ---------------------------------------------------------------------------

basic::Status Console::move_to(int row, int column) const {
    // Zero-based coordinates: the top-left cell is (0, 0).  The terminal
    // protocol itself is one-based, so the escape is emitted at +1.
    if (!in_range(row, 0, basic::console::max_rows - 1) ||
        !in_range(column, 0, basic::console::max_columns - 1)) {
        return basic::Status(basic::StatusCode::range);
    }
    char text[32];
    const int length = std::snprintf(text, sizeof(text), "\x1b[%d;%dH",
                                     row + 1, column + 1);
    if (length <= 0 || length >= static_cast<int>(sizeof(text))) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    return emit(std::string_view(text, static_cast<std::size_t>(length)));
}

basic::Status Console::set_colour(int colour) const {
    const int sgr = colour_sgr(colour);
    if (sgr < 0) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    char text[16];
    const int length = std::snprintf(text, sizeof(text), "\x1b[%dm", sgr);
    if (length <= 0 || length >= static_cast<int>(sizeof(text))) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    return emit(std::string_view(text, static_cast<std::size_t>(length)));
}

basic::Status Console::reset_colour() const {
    return emit("\x1b[0m");
}

basic::Status Console::show_cursor() const {
    return emit("\x1b[?25h");
}

basic::Status Console::hide_cursor() const {
    return emit("\x1b[?25l");
}

int Console::poll_key() const {
    auto& console = mm::stdio::selected_console();
    auto consume = [this](std::size_t count) {
        for (std::size_t i = count; i < leftover_len_; ++i)
            leftover_[i - count] = leftover_[i];
        leftover_len_ -= count;
    };
    auto fill = [this, &console]() -> bool {
        // Read whatever the transport has waiting into the retained buffer,
        // asking for no more than the room left, so no byte read is dropped.
        // Returns false when the transport has nothing (or cannot answer):
        // the poll is never fallible, so a held key stays retained.
        const std::size_t room = sizeof(leftover_) - leftover_len_;
        if (room == 0) return false;
        if (console.initialize() != mm::stdio::Status::Ok) return false;
        std::size_t count = 0;
        const auto status = console.read(
            std::span<std::byte>(leftover_ + leftover_len_, room), count);
        if (status != mm::stdio::Status::Ok || count == 0) return false;
        leftover_len_ += count;
        return true;
    };
    // The retained buffer holds whatever a poll did not consume, so a key
    // split across reads still decodes.  Decode the first key; hold an
    // incomplete sequence and report none for it.
    for (;;) {
        // A complete three-byte arrow sequence.
        if (leftover_len_ >= 3 && leftover_[0] == std::byte{0x1b} &&
            leftover_[1] == std::byte{'['}) {
            const auto c = static_cast<unsigned char>(leftover_[2]);
            const auto key = c == 'A' ? basic::console::key_up
                              : c == 'B' ? basic::console::key_down
                              : c == 'C' ? basic::console::key_right
                              : c == 'D' ? basic::console::key_left
                                          : basic::console::key_none;
            consume(3);
            return key;
        }
        if (leftover_len_ == 0) {
            // Nothing retained: fill from the transport.
            if (!fill()) return basic::console::key_none;
            continue;
        }
        const auto c = static_cast<unsigned char>(leftover_[0]);
        if (c == 0x1b) {
            // ESC is a possible arrow-sequence start.  It is held while the
            // second byte cannot rule the sequence out: it is '[' or not yet
            // present.  Try to complete it; when the transport has nothing
            // more, or the bytes definitively are not an arrow sequence,
            // settle.
            if (leftover_len_ < 2 || leftover_[1] == std::byte{'['}) {
                if (!fill()) return basic::console::key_none;
                continue;
            }
            // The second byte is definitively not '[': the ESC is the
            // escape key, not a sequence start.
            consume(1);
            return basic::console::key_escape;
        }
        if (c == '\n' || c == '\r') {
            consume(1);
            return basic::console::key_enter;
        }
        if (c == '\t') {
            consume(1);
            return basic::console::key_tab;
        }
        if (c == '\b' || c == 0x7f) {
            consume(1);
            return basic::console::key_backspace;
        }
        // An unmapped byte is consumed — it is not a key.
        consume(1);
        return basic::console::key_none;
    }
}

basic::Status Console::clear() const {
    // Spec 21.3: clear() leaves the cursor at row 0, column 0.
    return emit("\x1b[2J\x1b[H");
}

}  // namespace basic

namespace basic::console {

// Spec 1.7: the singleton has static initialization.
constinit basic::Console console;

}  // namespace basic::console
