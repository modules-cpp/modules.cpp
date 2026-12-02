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
// selected_console(); poll_key reads exactly one byte through the same console.

namespace basic::console {

namespace {

// ANSI SGR codes for the eight colours (0-7); colour_reset is 0.
int colour_sgr(int colour) {
    switch (colour) {
        case colour_black: return 30;
        case colour_red: return 31;
        case colour_green: return 32;
        case colour_yellow: return 33;
        case colour_blue: return 34;
        case colour_magenta: return 35;
        case colour_cyan: return 36;
        case colour_white: return 37;
        case colour_reset: return 0;
    }
    return -1;
}

bool in_range(int value, int lo, int hi) {
    return value >= lo && value <= hi;
}

// Emits text through mm.stdio's selected_console(); reports basic::Status.
basic::Status emit(std::string_view text) {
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
    return basic::success();
}

// Reads one byte through the selected console; on Ok `out` holds it.
basic::Status read_one(int& byte) {
    auto& console = mm::stdio::selected_console();
    std::byte buf[1];
    std::size_t count = 0;
    const auto status = console.read(buf, count);
    if (status != mm::stdio::Status::Ok) {
        return status == mm::stdio::Status::NotInitialized
                   ? basic::Status(basic::StatusCode::unsupported)
                   : basic::Status(basic::StatusCode::io_error);
    }
    if (count == 0) {
        return basic::Status(basic::StatusCode::end_of_input);
    }
    byte = static_cast<int>(buf[0]);
    return basic::success();
}

}  // namespace

// ---------------------------------------------------------------------------
// Console
// ---------------------------------------------------------------------------

basic::Status Console::move_to(int row, int column) const {
    if (!in_range(row, 1, max_rows) || !in_range(column, 1, max_columns)) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    char text[32];
    const int length = std::snprintf(text, sizeof(text), "\x1b[%d;%dH", row, column);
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

basic::Status Console::poll_key(int& byte) const {
    return read_one(byte);
}

basic::Status Console::clear() const {
    return emit("\x1b[2J");
}

// One instance, defined in the implementation.
Console console;

}  // namespace basic::console
