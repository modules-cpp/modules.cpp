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
// `poll_key` reads the waiting input and returns the key constant it maps
// to — never waits, never fails. The `Console` is one module-owned instance (spec 23.1).
//
// Spec 23.4: before every console write the module flushes `basic::stdio::out`,
// so mixed basic.stdio and basic.console output has an observable order.

export namespace basic {

// Spec 23.1: the Console resource — one module-owned instance, never
// declared, copied, returned, or stored by the program.
class Console {
public:
    // Move the cursor to (row, column), zero-based: the top-left cell is (0, 0).
    [[nodiscard]] basic::Status move_to(int row, int column) const;

    // Select a colour by its 0-8 constant; anything else reports invalid_argument.
    [[nodiscard]] basic::Status set_colour(int colour) const;

    // Reset to the default colour.
    [[nodiscard]] basic::Status reset_colour() const;

    // Show the cursor.
    [[nodiscard]] basic::Status show_cursor() const;

    // Hide the cursor.
    [[nodiscard]] basic::Status hide_cursor() const;

    // Read whatever the transport has waiting and return the key constant
    // the first key maps to. Never waits and never fails; returns key_none
    // when no key is waiting.  Bytes that a poll does not consume are held
    // across polls, so a key split across reads still decodes.  A complete
    // sequence decodes immediately — an ESC [ A/B/C/D maps to key_up,
    // key_down, key_right and key_left.  A lone ESC is a possible sequence
    // start: the poll returns key_none and the ESC stays retained until a
    // following byte settles it.  If the next byte is definitively not '[',
    // the ESC is the escape key and the poll returns key_escape; if the
    // sequence completes, the arrow key is returned.  Single bytes that
    // map to a key: enter (\n/\r), tab (\t) and backspace (\b/0x7f).
    // Anything else returns key_none.
    int poll_key() const;

    // Clear the screen.
    [[nodiscard]] basic::Status clear() const;

private:
    // Bytes a poll did not consume (or an incomplete sequence), kept
    // across polls.  Fixed-size, never allocates.
    mutable std::byte leftover_[16]{};
    mutable std::size_t leftover_len_ = 0;
};

}  // namespace basic

export namespace basic::console {

// Spec 23.2: the nine colour constants, pinned 0-8.
constexpr int black = 0;
constexpr int red = 1;
constexpr int green = 2;
constexpr int yellow = 3;
constexpr int blue = 4;
constexpr int magenta = 5;
constexpr int cyan = 6;
constexpr int white = 7;
constexpr int default_colour = 8;

// Spec 23.2: the nine key constants, pinned 0-8.
constexpr int key_none = 0;
constexpr int key_up = 1;
constexpr int key_down = 2;
constexpr int key_left = 3;
constexpr int key_right = 4;
constexpr int key_enter = 5;
constexpr int key_escape = 6;
constexpr int key_backspace = 7;
constexpr int key_tab = 8;

static_assert(black == 0 && red == 1 && green == 2 && yellow == 3 && blue == 4 &&
                  magenta == 5 && cyan == 6 && white == 7 && default_colour == 8,
              "the colours are pinned 0-8");
static_assert(key_none == 0 && key_up == 1 && key_down == 2 && key_left == 3 &&
                  key_right == 4 && key_enter == 5 && key_escape == 6 &&
                  key_backspace == 7 && key_tab == 8,
              "the keys are pinned 0-8");

// One instance, defined in the implementation.
extern basic::Console console;

// The screen bounds.  The profile spec names neither limit; the pins keep
// the methods bounded and honest.  Coordinates are zero-based: the top-left
// cell is (0, 0), and the last cell is (max_rows - 1, max_columns - 1).
constexpr int max_rows = 80;
constexpr int max_columns = 132;

}  // namespace basic::console
