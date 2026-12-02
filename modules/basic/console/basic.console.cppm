// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <string_view>

export module basic.console;

import basic;
import basic.stdio;
import mm.stdio;

// The `basic.console` module — a terminal-protocol layer over mm.stdio's
// Console transport.
//
// The bodies live in src/console.cpp: this file is the interface, the
// implementation is the implementation. Cursor movement, colour, and cursor
// show/hide emit escape bytes through mm.stdio's selected_console();
// `poll_key` reads one input byte through the same console. The `Console`
// stays a single module-owned instance (exactly as the source does — not an
// inline object in the interface).

export namespace basic::console {

// Pin 1: nine colour constants, 0-8. Numeric values pinned, not enum.
constexpr int colour_black = 0;
constexpr int colour_red = 1;
constexpr int colour_green = 2;
constexpr int colour_yellow = 3;
constexpr int colour_blue = 4;
constexpr int colour_magenta = 5;
constexpr int colour_cyan = 6;
constexpr int colour_white = 7;
constexpr int colour_reset = 8;

// Pin 2: nine key constants, 0-8. Numeric values pinned, not enum.
constexpr int key_enter = 0;
constexpr int key_backspace = 1;
constexpr int key_tab = 2;
constexpr int key_escape = 3;
constexpr int key_up = 4;
constexpr int key_down = 5;
constexpr int key_left = 6;
constexpr int key_right = 7;
constexpr int key_delete = 8;

// Pin 3: 18 constants in total (9 colours + 9 keys, each 0-8).
constexpr int colour_count = 9;
constexpr int key_count = 9;
constexpr int constants_total = 18;

static_assert(colour_black == 0 && colour_red == 1 && colour_green == 2 &&
                  colour_yellow == 3 && colour_blue == 4 && colour_magenta == 5 &&
                  colour_cyan == 6 && colour_white == 7 && colour_reset == 8,
              "the eight colours and reset are pinned 0-8");
static_assert(key_enter == 0 && key_backspace == 1 && key_tab == 2 &&
                  key_escape == 3 && key_up == 4 && key_down == 5 &&
                  key_left == 6 && key_right == 7 && key_delete == 8,
              "the nine keys are pinned 0-8");

// The Console resource: seven methods. The instance is module-owned.
class Console {
public:
    // Move the cursor to (row, column), 1-based. Escapes: CSI row;col H.
    // Row and column are bounded: 1 <= row <= max_rows and 1 <= column
    // <= max_columns; anything else reports invalid_argument.
    [[nodiscard]] basic::Status move_to(int row, int column) const;

    // Select a colour by its 0-8 constant. colour_reset is the escape for
    // reset_colour(). Any other value reports invalid_argument.
    [[nodiscard]] basic::Status set_colour(int colour) const;

    // Reset to the default colour: CSI 0m.
    [[nodiscard]] basic::Status reset_colour() const;

    // Show the cursor: CSI ?25h.
    [[nodiscard]] basic::Status show_cursor() const;

    // Hide the cursor: CSI ?25l.
    [[nodiscard]] basic::Status hide_cursor() const;

    // Read exactly one input byte through the console and write it into
    // `byte`. No line discipline: one byte, no buffering.
    [[nodiscard]] basic::Status poll_key(int& byte) const;

    // Clear the screen: CSI 2J.
    [[nodiscard]] basic::Status clear() const;
};

// One instance, defined in the implementation.
extern Console console;

// Pinned bounds used by the methods.
constexpr int max_rows = 80;
constexpr int max_columns = 132;

}  // namespace basic::console
