// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <string>
#include <string_view>

export module basic.stdio;

import basic;
import basic.runtime;
import mm.stdio;

// The `basic.stdio` module — three streams over mm.stdio's Console transport.
//
// The bodies live in src/stdio.cpp: this file is the interface, the
// implementation is the implementation. Formatting stays in this module —
// it is the only place the streams format — while the transport (write/read/
// flush) is mm.stdio's. `out` is buffered and unbuffered-at-exit, `err` is
// unbuffered, `in` is input-buffered.
//
// Stream discipline (spec 18):
// - insertion failure is sticky (the stream keeps a status and discarded
//   insertions are not retried);
// - `status(stream)` reports the sticky failure, whatever the stream is;
// - `clear_input(in)` clears only a recoverable failure state (format,
//   capacity, end-of-input as an extraction records it) and discards the
//   rest of the current line; a sticky device error is reported unchanged
//   and is not cleared;
// - input functions return results and consume a bad token, while `>>`
//   leaves `in` in a failed state until `clear_input`.
// - a zero-byte Ok read from the transport is "nothing is ready yet", not
//   an end-of-input: the read reports end_of_input but the stream stays
//   usable, so a caller can retry once bytes arrive.

export namespace basic::stdio {

// Pinned bounds, asserted by tests.
constexpr int output_buffer_capacity = 1024;
constexpr int input_capacity = 1024;

enum class StreamKind { out, err, in };

class Stream;

// One instance each, defined in the implementation.
extern Stream out;    // buffered
extern Stream err;    // unbuffered
extern Stream in;     // input buffer

struct Endl {};
extern const Endl endl;

class Stream {
public:
    Stream() = delete;
    explicit Stream(StreamKind kind);
    Stream(Stream&&) noexcept = default;
    Stream& operator=(Stream&&) noexcept = default;

    // Writes bytes to the transport.  `out` buffers until flush(); `err`
    // writes straight through; `in` has no output and reports
    // invalid_argument.
    [[nodiscard]] basic::Status write(std::string_view text);

    // Forces the transport to flush.  `out` first writes its buffer; `err`
    // flushes the console; `in` reports invalid_argument.
    [[nodiscard]] basic::Status flush();

    basic::Status read_byte(char& c);

    StreamKind kind_;

private:
    friend basic::Status status(Stream& s);
    friend basic::Status clear_input(Stream& s);
    friend basic::IntResult read_int(Stream& s);
    friend basic::ByteResult read_byte(Stream& s);
    friend basic::CharResult read_char(Stream& s);
    friend basic::StringResult read_word(Stream& s);
    friend basic::StringResult read_line(Stream& s);
    friend Stream& operator>>(Stream& s, int& value);
    friend Stream& operator>>(Stream& s, basic::byte& value);
    friend Stream& operator>>(Stream& s, char& value);
    friend Stream& operator>>(Stream& s, basic::String& value);

    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    // implementation details
    basic::Status flush_text(std::string_view text);
    basic::Status fill_pending();
    // Reads a whitespace-delimited token into out_text.  On failure the
    // token is fully consumed and a plain status is returned; a device failure
    // is returned unchanged.  On success the trailing whitespace is left in
    // the stream so a later clear_input discards only the rest of the current
    // line.  A zero-byte Ok read from the transport is "nothing ready yet",
    // not an end-of-input: it reports end_of_input but leaves the stream
    // usable.
    basic::Status read_token(basic::String& out_text);
    // Sets a recoverable failure state (as extraction failure requires);
    // cleared by clear_input.
    void set_recoverable_state(basic::StatusCode code);
    // Consumes the rest of the current token.
    void consume_rest_of_token();
    bool ensure_initialized();

    // `out`'s buffer.
    char buffer_[output_buffer_capacity]{};
    int buffer_len_ = 0;

    // `in`'s pending input + fail state.
    char pending_[input_capacity]{};
    int pending_len_ = 0;
    int pending_pos_ = 0;
    enum class FailState { ok, format, sticky };
    FailState fail_state_ = FailState::ok;
    basic::Status sticky_status_ = basic::Status{};
};

// The insertion set — the only place the streams format (spec 18.2).
// Insertion is sticky: once a stream fails, later insertions are discarded.
Stream& operator<<(Stream& s, const char* text);
Stream& operator<<(Stream& s, const basic::String& text);
Stream& operator<<(Stream& s, int value);
Stream& operator<<(Stream& s, basic::byte value);
Stream& operator<<(Stream& s, char value);
Stream& operator<<(Stream& s, bool value);
Stream& operator<<(Stream& s, basic::Status status);
Stream& operator<<(Stream& s, const basic::IntResult& result);
Stream& operator<<(Stream& s, const basic::ByteResult& result);
Stream& operator<<(Stream& s, const basic::CharResult& result);
Stream& operator<<(Stream& s, const basic::StringResult& result);
Stream& operator<<(Stream& s, Endl);

// Extraction — token reads from `in` (spec 18.6).  On failure the stream is
// left in a failed state until clear_input.
Stream& operator>>(Stream& s, int& value);
Stream& operator>>(Stream& s, basic::byte& value);
Stream& operator>>(Stream& s, char& value);
Stream& operator>>(Stream& s, basic::String& value);

// The stream's status (spec 18.3): output sticky failure, and the input
// report the guards trust.  Never silently clears.
basic::Status status(Stream& s);

// Clears a recoverable failure state (format, capacity, or an end-of-input
// recorded by an extraction) and discards the rest of the current line
// (spec 18.7).  A sticky device error is reported unchanged and is not
// cleared.
basic::Status clear_input(Stream& s);

// The five input functions (spec 18.4).  Each takes the input stream and
// returns a result; a bad token is consumed and a bad-token failure leaves
// a recoverable format state.  A zero-byte Ok read is "nothing ready yet",
// not an end-of-input: the read reports end_of_input but leaves the stream
// usable.  A device error is sticky.
basic::IntResult read_int(Stream& s);
basic::ByteResult read_byte(Stream& s);
basic::CharResult read_char(Stream& s);
basic::StringResult read_word(Stream& s);
basic::StringResult read_line(Stream& s);

}  // namespace basic::stdio
