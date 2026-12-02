// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <string>
#include <string_view>

export module basic.stdio;

import basic;
import mm.stdio;

// The `basic.stdio` module — three streams over mm.stdio's Console transport.
//
// The bodies live in src/stdio.cpp: this file is the interface, the
// implementation is the implementation. Formatting stays in this module —
// it is the only place the streams format — while the transport (write/read/
// flush) is mm.stdio's. `out` is buffered, `err` unbuffered, `in` input-buffered.
//
// `in`'s sticky-vs-recoverable discipline is a basic.stdio rule: a format
// failure is recoverable via clear_input(), any other failure is sticky.
// mm.stdio only reports mm::stdio::Status, so the adapter layers the
// state machine on top.

export namespace basic::stdio {

// Pinned bounds, asserted by tests.
constexpr int output_buffer_capacity = 1024;
constexpr int input_capacity = 1024;

enum class StreamKind { out, err, in };

class Stream {
public:
    Stream() = delete;
    explicit Stream(StreamKind kind);
    Stream(Stream&&) noexcept = default;
    Stream& operator=(Stream&&) noexcept = default;

    // Writes bytes to the transport. `out` buffers until flush(); `err` writes
    // straight through; `in` has no output and reports invalid_argument.
    [[nodiscard]] basic::Status write(std::string_view text);

    // Forces the transport to flush. `out` first writes its buffer; `err`
    // flushes the console; `in` reports invalid_argument.
    [[nodiscard]] basic::Status flush();

    // Reads one byte into c. `in` only; reports format/end_of_input/io_error.
    [[nodiscard]] basic::Status read_byte(char& c);

    StreamKind kind_;

private:
    friend void clear_input();
    friend basic::Status read_line(basic::String& out_text);
    friend basic::Status read_int(int& value);
    friend basic::Status read_byte(basic::byte& value);
    friend basic::Status read_char(char& value);
    friend basic::Status read_bool(bool& value);
    friend Stream& operator>>(Stream& s, int& value);
    friend Stream& operator>>(Stream& s, basic::byte& value);
    friend Stream& operator>>(Stream& s, char& value);
    friend Stream& operator>>(Stream& s, bool& value);

    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    // implementation details
    basic::Status flush_text(std::string_view text);
    basic::Status fill_pending();
    bool read_token(basic::String& out_text);
    bool ensure_initialized();

    // out's buffer.
    char buffer_[output_buffer_capacity]{};
    int buffer_len_ = 0;

    // in's pending input + fail state.
    char pending_[input_capacity]{};
    int pending_len_ = 0;
    int pending_pos_ = 0;
    enum class FailState { ok, format, sticky };
    FailState fail_state_ = FailState::ok;
    basic::Status sticky_status_ = basic::Status{};
};

// One instance each, defined in the implementation.
extern Stream out;   // buffered
extern Stream err;   // unbuffered
extern Stream in;    // input buffer

struct Endl {};

// One instance each, defined in the implementation.
extern const Endl endl;

// The insertion set — the only place the streams format.
Stream& operator<<(Stream& s, const char* text);
Stream& operator<<(Stream& s, const basic::String& text);
Stream& operator<<(Stream& s, int value);
Stream& operator<<(Stream& s, basic::byte value);
Stream& operator<<(Stream& s, char value);
Stream& operator<<(Stream& s, bool value);
Stream& operator<<(Stream& s, basic::Status status);
Stream& operator<<(Stream& s, const basic::IntResult& result);
Stream& operator<<(Stream& s, Endl);

// Extraction — token reads from `in`.
Stream& operator>>(Stream& s, int& value);
Stream& operator>>(Stream& s, basic::byte& value);
Stream& operator>>(Stream& s, char& value);
Stream& operator>>(Stream& s, bool& value);

// The five read functions.
basic::Status read_line(basic::String& out_text);
basic::Status read_int(int& value);
basic::Status read_byte(basic::byte& value);
basic::Status read_char(char& value);
basic::Status read_bool(bool& value);

// Clears the `in` buffer and any recoverable format-fail state.
void clear_input();

}  // namespace basic::stdio
