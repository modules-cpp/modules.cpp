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
    // Arrow keys arrive as three-byte CSI sequences (ESC [ A/B/C/D), so the
    // buffer holds the sequence when it is waiting.  A plain ESC alone is
    // key_escape.
    std::byte buf[3];
    std::size_t count = 0;
    const auto status = console.read(buf, count);
    if (status != mm::stdio::Status::Ok || count == 0) {
        // Not waiting, or the device could not answer: the poll is never
        // fallible (spec 23.3) — the answer is key_none.
        return basic::console::key_none;
    }
    if (count >= 3 && buf[0] == std::byte{0x1b} && buf[1] == std::byte{'['}) {
        switch (static_cast<unsigned char>(buf[2])) {
            case 'A':
                return basic::console::key_up;
            case 'B':
                return basic::console::key_down;
            case 'C':
                return basic::console::key_right;
            case 'D':
                return basic::console::key_left;
            default:
                return basic::console::key_none;
        }
    }
    switch (static_cast<unsigned char>(buf[0])) {
        case '\n':
        case '\r':
            return basic::console::key_enter;
        case '\t':
            return basic::console::key_tab;
        case '\b':
        case 0x7f:
            return basic::console::key_backspace;
        case 0x1b:
            return basic::console::key_escape;
        default:
            return basic::console::key_none;
    }
}

basic::Status Console::clear() const {
    return emit("\x1b[2J");
}

}  // namespace basic

namespace basic::console {

basic::Console console;

}  // namespace basic::console
