// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// A stand-in console whose far end has a bounded appetite — a bounded far end
// is what makes the stream discipline observable: overflow of the buffer,
// a reader that stops reading, and a transport error are all visible.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

import mm.stdio;
import mm.test;
import basic;
import basic.stdio;

namespace {

inline bool ok(const basic::Status& s) { return s.ok(); }

using mm::test::expect;
using namespace basic::stdio;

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
        // A reader that stops reading accepts nothing.
        const auto room = reader_stopped ? 0 : std::ptrdiff_t(capacity) - ptrdiff_t(accepted.size());
        const auto count = data.size() < static_cast<std::size_t>(room)
                               ? data.size()
                               : static_cast<std::size_t>(room);
        accepted.insert(accepted.end(), data.begin(), data.begin() + count);
        written = count;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status read(std::span<std::byte> data,
                                         std::size_t& count) override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        const auto available = pending.size() - consumed;
        const auto take = data.size() < static_cast<std::size_t>(available)
                              ? data.size()
                              : static_cast<std::size_t>(available);
        for (std::size_t i = 0; i < take; ++i)
            data[i] = pending[consumed + i];
        consumed += take;
        count = take;
        if (forced != mm::stdio::Status::Ok) return forced;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status flush() override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        if (forced != mm::stdio::Status::Ok) return forced;
        ++flushes;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status connected(bool& value) override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        value = link_connected;
        return mm::stdio::Status::Ok;
    }

    void reset() {
        initialized = false;
        link_connected = true;
        capacity = 1024;
        reader_stopped = false;
        accepted.clear();
        pending.clear();
        consumed = 0;
        flushes = 0;
        forced = mm::stdio::Status::Ok;
    }

    bool initialized = false;
    bool link_connected = true;
    bool reader_stopped = false;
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

void reset() {
    mm::stdio::set_console(stand);
    stand.reset();
    out = Stream(StreamKind::out);
    err = Stream(StreamKind::err);
    in = Stream(StreamKind::in);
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
// the constants
// ---------------------------------------------------------------------------

void constants_are_pinned() {
    expect(output_buffer_capacity == 1024, "output buffer is 1024");
    expect(input_capacity == 1024, "input is 1024");
    static_assert(output_buffer_capacity == 1024);
    static_assert(input_capacity == 1024);
}

// ---------------------------------------------------------------------------
// out is buffered
// ---------------------------------------------------------------------------

void out_buffers_until_flush() {
    reset();
    expect(ok(out.write("buffered")), "a write succeeds");
    expect(accepted() == "", "the buffer does not reach the transport before flush");
    expect(ok(out.flush()), "a flush succeeds");
    expect(accepted() == "buffered", "the buffer reaches the transport on flush");
}

void out_auto_flushes_when_full() {
    reset();
    stand.capacity = 4000;  // room for the whole write, so the transport takes it all
    std::string big(3000, 'x');
    expect(ok(out.write(big)), "a large write succeeds");
    // The buffer is 1024, so a 3000-byte write flushes at least twice on its own.
    expect(accepted().size() >= 2048, "a full buffer flushes repeatedly");
}

// ---------------------------------------------------------------------------
// err is unbuffered
// ---------------------------------------------------------------------------

void err_writes_straight_through() {
    reset();
    expect(ok(err.write("err")), "a write succeeds");
    expect(accepted() == "err", "err writes without a flush");
    expect(stand.flushes == 0, "err does not flush the transport per write");
    expect(ok(err.flush()), "a flush succeeds");
    expect(stand.flushes == 1, "an explicit flush forces the console flush");
}

// ---------------------------------------------------------------------------
// Endl writes a newline and flushes
// ---------------------------------------------------------------------------

void endl_emits_newline_and_flushes() {
    reset();
    auto& out_ref = out;
    out_ref << "line" << endl;
    expect(accepted() == "line\n", "Endl emits a newline");
    expect(stand.flushes == 1, "Endl flushes the stream");
}

// ---------------------------------------------------------------------------
// insertion set
// ---------------------------------------------------------------------------

void insertion_formats_values_here() {
    reset();
    auto& out_ref = out;
    out_ref << "int=" << 42 << " char=" << 'x' << " bool=" << true
            << " byte=" << static_cast<basic::byte>(7)
            << " string=" << basic::String{"hi"}
            << " status=" << basic::success()
            << " intresult=" << basic::IntResult::with(99);
    static_cast<void>(out_ref.flush());
    const std::string text = accepted();
    expect(text.find("int=42") != std::string::npos, "int formats as decimal");
    expect(text.find("char=x") != std::string::npos, "char writes itself");
    expect(text.find("bool=true") != std::string::npos, "bool formats as true/false");
    expect(text.find("byte=7") != std::string::npos, "byte formats as decimal");
    expect(text.find("string=hi") != std::string::npos, "string writes itself");
    expect(text.find("status=the operation succeeded") != std::string::npos,
           "status writes its description");
    expect(text.find("intresult=99") != std::string::npos, "an ok result writes its value");
}

void insertion_of_failed_result_writes_description() {
    reset();
    auto& out_ref = out;
    out_ref << "failed=" << basic::IntResult::failed(basic::StatusCode::range);
    static_cast<void>(out_ref.flush());
    expect(accepted().find("a value was outside the permitted range") != std::string::npos,
           "a failed result writes its description");
}

// ---------------------------------------------------------------------------
// in reads
// ---------------------------------------------------------------------------

void read_line_reads_up_to_newline() {
    reset();
    offer_bytes("first\nsecond\n");
    basic::String line;
    expect(ok(read_line(line)), "a line reads");
    expect(line.length() == 5 && std::string_view(line.data(), line.length()) == "first",
           "the first line is exact");
    expect(ok(read_line(line)), "the second line reads");
    expect(line.length() == 6 && std::string_view(line.data(), line.length()) == "second",
           "the second line is exact");
    expect(!ok(read_line(line)), "end of input is a failure");
}

void read_int_reads_a_token() {
    reset();
    offer_bytes("42 99\n");
    int value = 0;
    expect(ok(read_int(value)), "an int reads");
    expect(value == 42, "the value is exact");
    expect(ok(read_int(value)), "the second int reads");
    expect(value == 99, "the second value is exact");
}

void read_int_fails_on_malformed_token() {
    reset();
    offer_bytes("abc\n");
    int value = 0;
    expect(!ok(read_int(value)), "a malformed token is a failure");
    // format failures are recoverable via clear_input
    clear_input();
    expect(!ok(read_int(value)), "the stream is still at end of input");
}

void read_byte_checks_range() {
    reset();
    offer_bytes("300\n");
    basic::byte value = 0;
    expect(!ok(read_byte(value)), "an out-of-range byte is a failure");
    reset();
    offer_bytes("42\n");
    expect(ok(read_byte(value)), "a valid byte reads");
    expect(value == 42, "the value is exact");
}

void read_char_reads_one_byte() {
    reset();
    offer_bytes("x");
    char c = '\0';
    expect(ok(read_char(c)), "a char reads");
    expect(c == 'x', "the char is exact");
}

void read_bool_reads_bools() {
    reset();
    offer_bytes("true false\n");
    bool v = false;
    expect(ok(read_bool(v)) && v, "true reads");
    expect(ok(read_bool(v)) && !v, "false reads");
}

// ---------------------------------------------------------------------------
// sticky-vs-recoverable
// ---------------------------------------------------------------------------

void format_failure_is_recoverable_via_clear_input() {
    reset();
    offer_bytes("abc\n");
    int value = 0;
    expect(!ok(read_int(value)), "a malformed token fails");
    // sticky-ish until cleared: subsequent reads report format
    const auto second = read_int(value);
    expect(!ok(second), "a format-failed stream stays format-failed");
    clear_input();
    // after clear_input the stream is empty: end of input
    const auto third = read_int(value);
    expect(!ok(third), "an empty stream reports end of input");
    expect(third.code() == basic::StatusCode::end_of_input, "the failure is end of input");
}

void transport_failure_is_sticky() {
    reset();
    // force the console to fail its read
    stand.forced = mm::stdio::Status::TransportError;
    offer_bytes("x");
    int value = 0;
    expect(!ok(read_int(value)), "a transport failure is a failure");
    // sticky: a second read reports the same failure, not a different one
    const auto second = read_int(value);
    expect(!ok(second), "the failure is sticky");
    expect(second.code() == basic::StatusCode::io_error, "the sticky code is io_error");
}

// in writes are invalid
void in_has_no_output() {
    reset();
    const auto status = in.write("nope");
    expect(!ok(status), "writing to in fails");
    expect(status.code() == basic::StatusCode::invalid_argument,
           "writing to in is invalid_argument");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"out buffers until flush", &out_buffers_until_flush},
    {"out flushes when full", &out_auto_flushes_when_full},
    {"err writes unbuffered", &err_writes_straight_through},
    {"Endl emits a newline and flushes", &endl_emits_newline_and_flushes},
    {"insertion formats values", &insertion_formats_values_here},
    {"insertion of a failed result writes its description", &insertion_of_failed_result_writes_description},
    {"read_line reads up to newline", &read_line_reads_up_to_newline},
    {"read_int reads a token", &read_int_reads_a_token},
    {"read_int fails on malformed token", &read_int_fails_on_malformed_token},
    {"read_byte checks range", &read_byte_checks_range},
    {"read_char reads one byte", &read_char_reads_one_byte},
    {"read_bool reads bools", &read_bool_reads_bools},
    {"format failure is recoverable via clear_input", &format_failure_is_recoverable_via_clear_input},
    {"transport failure is sticky", &transport_failure_is_sticky},
    {"in has no output", &in_has_no_output},
};

const mm::test::registrar reg{"basic.stdio", cases};

}  // namespace
