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
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status connected(bool& value) override {
        value = true;
        return mm::stdio::Status::Ok;
    }

    void reset() {
        initialized = false;
        capacity = 1024;
        accepted.clear();
        pending.clear();
        consumed = 0;
        forced = mm::stdio::Status::Ok;
    }

    bool initialized = false;
    std::size_t capacity = 1024;
    std::vector<std::byte> accepted;
    std::vector<std::byte> pending;
    std::size_t consumed = 0;
    mm::stdio::Status forced = mm::stdio::Status::Ok;
};

StandConsole stand;

struct Register {
    Register() { mm::stdio::set_console(stand); }
};
const Register registered;

// Reset the console and re-register the stand so every case exercises the
// portable interface through this stand.
void reset() {
    mm::stdio::set_console(stand);
    stand.reset();
    stand.initialized = true;  // as a real caller would
}

void offer_bytes(const char* text) {
    stand.pending.clear();
    stand.consumed = 0;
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
    expect(colour_black == 0 && colour_reset == 8, "colours pinned 0-8");
    expect(key_enter == 0 && key_delete == 8, "keys pinned 0-8");
    expect(colour_count == 9 && key_count == 9, "nine colours and keys");
    expect(constants_total == 18, "18 constants total");
    static_assert(constants_total == 18);
}

// ---------------------------------------------------------------------------
// move_to
// ---------------------------------------------------------------------------

void move_to_emits_csi() {
    reset();
    expect(ok(console.move_to(3, 5)), "move_to succeeds");
    expect(accepted() == "\x1b[3;5H", "the escape is emitted");
}

void move_to_rejects_out_of_range() {
    reset();
    expect(!ok(console.move_to(0, 1)), "a zero row is refused");
    expect(!ok(console.move_to(1, 0)), "a zero column is refused");
    expect(!ok(console.move_to(81, 1)), "a row past max_rows is refused");
    expect(!ok(console.move_to(1, 133)), "a column past max_columns is refused");
    expect(accepted() == "", "a refused move emits nothing");
}

void move_to_at_the_bounds_emits() {
    reset();
    expect(ok(console.move_to(1, 1)), "the first cell emits");
    expect(ok(console.move_to(80, 132)), "the last cell emits");
    expect(accepted() == "\x1b[1;1H\x1b[80;132H", "both cells emit their escapes");
}

// ---------------------------------------------------------------------------
// colour
// ---------------------------------------------------------------------------

void set_colour_emits_sgr() {
    reset();
    expect(ok(console.set_colour(colour_red)), "a colour selection emits");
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
    expect(accepted() == "\x1b[2J", "the clear escape is emitted");
}

// ---------------------------------------------------------------------------
// poll_key
// ---------------------------------------------------------------------------

void poll_key_reads_exactly_one_byte() {
    reset();
    offer_bytes("x");
    int byte = -1;
    expect(ok(console.poll_key(byte)), "poll_key succeeds");
    expect(byte == 'x', "the byte is exact");
    expect(stand.consumed == 1, "exactly one byte is consumed");
}

void poll_key_reports_end_of_input() {
    reset();
    offer_bytes("");
    int byte = -1;
    expect(!ok(console.poll_key(byte)), "an empty console is a failure");
}

void poll_key_reads_bytes_in_order() {
    reset();
    offer_bytes("abc");
    int first = -1, second = -1, third = -1;
    expect(ok(console.poll_key(first)), "the first poll succeeds");
    expect(ok(console.poll_key(second)), "the second poll succeeds");
    expect(ok(console.poll_key(third)), "the third poll succeeds");
    expect(first == 'a' && second == 'b' && third == 'c', "the bytes arrive in order");
    expect(stand.consumed == 3, "three bytes are consumed");
}

// ---------------------------------------------------------------------------
// transport failure honesty
// ---------------------------------------------------------------------------

void transport_failure_is_reported() {
    reset();
    stand.forced = mm::stdio::Status::TransportError;
    expect(!ok(console.clear()), "a transport failure fails the escape");
    stand.forced = mm::stdio::Status::Ok;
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
    {"clear emits CSI 2J", &clear_emits_csi_2j},
    {"poll_key reads exactly one byte", &poll_key_reads_exactly_one_byte},
    {"poll_key reports end of input", &poll_key_reports_end_of_input},
    {"poll_key reads bytes in order", &poll_key_reads_bytes_in_order},
    {"transport failure is reported", &transport_failure_is_reported},
};

const mm::test::registrar reg{"basic.console", cases};

}  // namespace
