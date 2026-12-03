// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// A stand-in console whose far end has a bounded appetite: what a caller sees
// when the other side stops reading, recorded for assertions.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

import mm.stdio;
import mm.test;
import basic;
import basic.stdio;
import basic.console;

namespace {

inline bool ok(const basic::Status& s) { return s.ok(); }

using mm::test::expect;
using namespace basic::console;

class StandConsole : public mm::stdio::Console {
public:
    [[nodiscard]] mm::stdio::Status initialize() override {
        initialized = true;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status write(std::span<const std::byte> data,
                                          std::size_t& written) override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        if (forced != mm::stdio::Status::Ok) return forced;
        const auto room = capacity - accepted.size() < 0
                              ? 0
                              : static_cast<std::size_t>(capacity) - accepted.size();
        const auto take = data.size() < room ? data.size() : room;
        accepted.insert(accepted.end(), data.begin(), data.begin() + take);
        written = take;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status read(std::span<std::byte> data,
                                         std::size_t& count) override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        if (forced != mm::stdio::Status::Ok) return forced;
        const auto available = pending.size() - consumed;
        const auto take = data.size() < static_cast<std::size_t>(available)
                              ? data.size()
                              : static_cast<std::size_t>(available);
        for (std::size_t i = 0; i < take; ++i)
            data[i] = pending[consumed + i];
        consumed += take;
        count = take;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status flush() override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        if (forced != mm::stdio::Status::Ok) return forced;
        ++flushes;
        return mm::stdio::Status::Ok;
    }

    void reset() {
        initialized = false;
        capacity = 1024;
        accepted.clear();
        pending.clear();
        consumed = 0;
        flushes = 0;
        forced = mm::stdio::Status::Ok;
    }

    bool initialized = false;
    std::size_t capacity = 1024;
    std::vector<std::byte> accepted;
    std::vector<std::byte> pending;
    std::size_t consumed = 0;
    std::size_t flushes = 0;
    mm::stdio::Status forced = mm::stdio::Status::Ok;
};

StandConsole stand;

struct Register {
    Register() { mm::stdio::set_console(stand); }
};
const Register registered;

// Reset the console, its transport, and the stdio stream so every case
// exercises the portable interface through this stand.
void reset() {
    mm::stdio::set_console(stand);
    stand.reset();
    stand.initialized = true;  // as a real caller would
    basic::stdio::out = basic::stdio::Stream(basic::stdio::StreamKind::out);
    basic::console::console = basic::Console();  // a fresh console: no retained bytes
}

void offer_bytes(const std::string& text) {
    stand.pending.clear();
    stand.consumed = 0;
    for (const char c : text)
        stand.pending.push_back(static_cast<std::byte>(c));
}

// Append bytes to the queued input without clearing it, simulating a
// transport that delivers part of a key and more of it later.
void offer_more_bytes(const char* text) {
    for (const char* p = text; *p != '\0'; ++p)
        stand.pending.push_back(static_cast<std::byte>(*p));
}

std::string accepted() {
    std::string text;
    for (const auto b : stand.accepted)
        text.push_back(static_cast<char>(b));
    return text;
}

// ---------------------------------------------------------------------------
// constants
// ---------------------------------------------------------------------------

void constants_are_pinned() {
    expect(black == 0 && red == 1 && green == 2 && yellow == 3 && blue == 4 &&
               magenta == 5 && cyan == 6 && white == 7 && default_colour == 8,
           "colours are pinned 0-8");
    expect(key_none == 0 && key_up == 1 && key_down == 2 && key_left == 3 &&
               key_right == 4 && key_enter == 5 && key_escape == 6 &&
               key_backspace == 7 && key_tab == 8,
           "keys are pinned 0-8");
    static_assert(black == 0 && default_colour == 8);
    static_assert(key_none == 0 && key_tab == 8);
}

// ---------------------------------------------------------------------------
// move_to
// ---------------------------------------------------------------------------

void move_to_emits_csi() {
    reset();
    expect(ok(console.move_to(3, 5)), "move_to succeeds");
    expect(accepted() == "\x1b[4;6H", "the escape is emitted at zero-based (3, 5)");
}

void move_to_rejects_out_of_range() {
    reset();
    expect(!ok(console.move_to(-1, 1)), "a negative row is refused");
    expect(console.move_to(-1, 1).code() == basic::StatusCode::range, "the refusal is range");
    expect(!ok(console.move_to(1, -1)), "a negative column is refused");
    expect(!ok(console.move_to(80, 1)), "a row past max_rows is refused");
    expect(!ok(console.move_to(1, 132)), "a column past max_columns is refused");
    expect(accepted() == "", "a refused move emits nothing");
}

void move_to_at_the_bounds_emits() {
    reset();
    expect(ok(console.move_to(0, 0)), "the top-left cell emits");
    expect(ok(console.move_to(79, 131)), "the bottom-right cell emits");
    expect(accepted() == "\x1b[1;1H\x1b[80;132H",
           "both cells emit their escapes, zero-based input, 1-based escape");
}

// ---------------------------------------------------------------------------
// colour
// ---------------------------------------------------------------------------

void set_colour_emits_sgr() {
    reset();
    expect(ok(console.set_colour(red)), "a colour selection emits");
    expect(accepted() == "\x1b[31m", "red is SGR 31");
}

void set_colour_covers_all_nine() {
    reset();
    for (int colour = 0; colour <= 8; ++colour) {
        const auto status = console.set_colour(colour);
        expect(ok(status), "every colour selection succeeds");
    }
    expect(accepted().size() > 0, "all nine colours emit");
}

void set_colour_rejects_unknown() {
    reset();
    expect(!ok(console.set_colour(9)), "a nonexistent colour is refused");
    expect(!ok(console.set_colour(-1)), "a negative colour is refused");
    expect(accepted() == "", "a refused colour emits nothing");
}

void reset_colour_emits_zero() {
    reset();
    expect(ok(console.reset_colour()), "reset succeeds");
    expect(accepted() == "\x1b[0m", "the reset escape is emitted");
}

// ---------------------------------------------------------------------------
// cursor show/hide
// ---------------------------------------------------------------------------

void show_cursor_emits_h() {
    reset();
    expect(ok(console.show_cursor()), "show succeeds");
    expect(accepted() == "\x1b[?25h", "the show-cursor escape is emitted");
}

void hide_cursor_emits_l() {
    reset();
    expect(ok(console.hide_cursor()), "hide succeeds");
    expect(accepted() == "\x1b[?25l", "the hide-cursor escape is emitted");
}

// ---------------------------------------------------------------------------
// clear
// ---------------------------------------------------------------------------

void clear_emits_csi_2j() {
    reset();
    expect(ok(console.clear()), "clear succeeds");
    expect(accepted() == "\x1b[2J\x1b[H", "the clear and home escapes are emitted");
}

// ---------------------------------------------------------------------------
// flush-before-write (spec 23.4)
// ---------------------------------------------------------------------------

void console_flushes_stdio_out_before_each_write() {
    reset();
    static_cast<void>(basic::stdio::out << "pending output");
    expect(accepted() == "", "the stdio buffer is not yet visible");
    static_cast<void>(console.clear());
    expect(accepted() == "pending output\x1b[2J\x1b[H",
           "the stdio buffer is flushed before the console escape");
}

// ---------------------------------------------------------------------------
// poll_key
// ---------------------------------------------------------------------------

void poll_key_returns_enter_for_newline() {
    reset();
    offer_bytes("\n");
    expect(console.poll_key() == key_enter, "a newline maps to key_enter");
    expect(stand.consumed == 1, "exactly one byte is consumed");
}

void poll_key_returns_tab_and_backspace() {
    reset();
    offer_bytes("\t");
    expect(console.poll_key() == key_tab, "a tab maps to key_tab");
    reset();
    offer_bytes("\x7f");
    expect(console.poll_key() == key_backspace, "a DEL maps to key_backspace");
}

void poll_key_holds_a_lone_escape_as_a_possible_sequence() {
    reset();
    offer_bytes("\x1b");
    // A lone ESC is held as a possible arrow-sequence start and returns none.
    expect(console.poll_key() == key_none, "a lone ESC is not key_escape");
    // The escape byte stays retained: the sequence completes on the next poll.
    offer_more_bytes("[A");
    expect(console.poll_key() == key_up, "ESC + [ A across reads decodes as key_up");
}

void poll_key_returns_none_for_unmapped_bytes() {
    reset();
    offer_bytes("x");
    expect(console.poll_key() == key_none, "a plain byte is key_none");
}

void poll_key_returns_none_when_nothing_waits() {
    reset();
    offer_bytes("");
    expect(console.poll_key() == key_none, "an empty console is key_none, not an error");
}

// ---------------------------------------------------------------------------
// transport failure honesty
// ---------------------------------------------------------------------------

void transport_failure_is_reported() {
    reset();
    stand.forced = mm::stdio::Status::TransportError;
    expect(!ok(console.clear()), "a transport failure fails the escape");
    // tidy up: the stand must not stay dead for the normal-exit hook
    reset();
}

void poll_key_maps_arrow_sequences() {
    reset();
    offer_bytes("\x1b[A");
    expect(console.poll_key() == key_up, "ESC [ A maps to key_up");
    reset();
    offer_bytes("\x1b[B");
    expect(console.poll_key() == key_down, "ESC [ B maps to key_down");
    reset();
    offer_bytes("\x1b[C");
    expect(console.poll_key() == key_right, "ESC [ C maps to key_right");
    reset();
    offer_bytes("\x1b[D");
    expect(console.poll_key() == key_left, "ESC [ D maps to key_left");
}

void poll_key_maps_unknown_sequences_to_none() {
    reset();
    offer_bytes("\x1b[E");
    expect(console.poll_key() == key_none, "an unmapped sequence is key_none");
}

void poll_key_keeps_two_keys_queued_in_one_read() {
    reset();
    offer_bytes("\n\t");
    expect(console.poll_key() == key_enter, "the first queued key is enter");
    expect(console.poll_key() == key_tab, "the second queued key is tab");
}

void poll_key_decodes_an_arrow_split_across_reads() {
    reset();
    offer_bytes("\x1b");
    expect(console.poll_key() == key_none, "a lone ESC is held");
    offer_more_bytes("[A");
    expect(console.poll_key() == key_up, "the split sequence completes as key_up");
}

void poll_key_settles_a_lone_escape_once_the_sequence_cannot_form() {
    reset();
    offer_bytes("\x1b");
    expect(console.poll_key() == key_none, "a lone ESC is held");
    offer_more_bytes("x");
    expect(console.poll_key() == key_escape,
           "a non-[ byte after ESC settles the ESC as escape");
    expect(console.poll_key() == key_none,
           "the trailing byte was consumed as unmapped");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"move_to emits escape", &move_to_emits_csi},
    {"move_to refuses out of range", &move_to_rejects_out_of_range},
    {"move_to at the bounds emits", &move_to_at_the_bounds_emits},
    {"set_colour emits SGR", &set_colour_emits_sgr},
    {"set_colour covers all nine", &set_colour_covers_all_nine},
    {"set_colour refuses unknown", &set_colour_rejects_unknown},
    {"reset_colour emits zero", &reset_colour_emits_zero},
    {"show_cursor emits h", &show_cursor_emits_h},
    {"hide_cursor emits l", &hide_cursor_emits_l},
    {"clear emits CSI 2J and homes the cursor", &clear_emits_csi_2j},
    {"console flushes stdio out before each write", &console_flushes_stdio_out_before_each_write},
    {"poll_key maps enter", &poll_key_returns_enter_for_newline},
    {"poll_key maps tab and backspace", &poll_key_returns_tab_and_backspace},
    {"poll_key holds a lone escape as a possible sequence", &poll_key_holds_a_lone_escape_as_a_possible_sequence},
    {"poll_key maps unmapped bytes to none", &poll_key_returns_none_for_unmapped_bytes},
    {"poll_key maps the arrow keys", &poll_key_maps_arrow_sequences},
    {"poll_key maps unknown sequences to none", &poll_key_maps_unknown_sequences_to_none},
    {"poll_key keeps two keys queued in one read", &poll_key_keeps_two_keys_queued_in_one_read},
    {"poll_key decodes an arrow split across reads", &poll_key_decodes_an_arrow_split_across_reads},
    {"poll_key settles a held escape once the sequence cannot form", &poll_key_settles_a_lone_escape_once_the_sequence_cannot_form},
    {"poll_key returns none when nothing waits", &poll_key_returns_none_when_nothing_waits},
    {"transport failure is reported", &transport_failure_is_reported},
};

const mm::test::registrar reg{"basic.console", cases};

}  // namespace
