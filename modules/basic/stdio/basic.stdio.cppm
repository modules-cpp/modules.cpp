// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <string>
#include <string_view>

export module basic.stdio;

import basic;
import basic.runtime;
import basic.config;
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
//   capacity) and discards the rest of the current line; a sticky
//   device error is reported unchanged and is not cleared;
// - input functions return results and consume a bad token, while `>>`
//   leaves `in` in a failed state until `clear_input`.
// - a zero-byte Ok read from the transport is "nothing ready yet", not an
//   end-of-input.  On a console that can wait, the stream waits up to
//   basic::config::stdio_input_wait_ms and reads again; otherwise, or when
//   the wait ends empty, the read reports timeout, keeps the partial
//   token/line retained across calls, and leaves the stream usable.
// - the transport's EndOfInput ends the input.  A token or line already
//   begun completes with it; the end becomes the sticky end_of_input on the
//   next read that finds nothing left, or at once when a read had nothing.

export namespace basic::stdio {

// Buffer bounds.  The output and input buffers are this module's own; a
// retained partial token or line is at most one String, so its buffer is
// sized from the target configuration.
constexpr int output_buffer_capacity = 1024;
constexpr int input_capacity = 1024;
constexpr int remainder_capacity = basic::config::string_capacity;
constexpr int input_wait_ms = basic::config::stdio_input_wait_ms;

enum class StreamKind { out, err, in };

class Stream;

// One instance each, defined in the implementation.
extern Stream out;    // buffered
extern Stream err;    // unbuffered
extern Stream in;     // input buffer

struct Endl {};
extern const Endl endl;

// Library-internal hooks for the Level 2 extraction of basic.math (spec
// 25.6): read one token as extraction does, and record a failed extraction
// the way the built-in extractions do.  Not part of the profile interface.
namespace detail {
basic::Status extract_token(Stream& s, basic::String& token);
void record_extraction_failure(Stream& s, basic::Status status);
}  // namespace detail

class Stream {
public:
    Stream() = delete;
    // constexpr, so the three singletons have static initialization (spec
    // 1.7) and their definitions can be constinit.
    constexpr explicit Stream(StreamKind kind) : kind_(kind) {}
    Stream(Stream&&) noexcept = default;
    Stream& operator=(Stream&&) noexcept = default;

    // Writes bytes to the transport.  `out` buffers until flush(); `err`
    // writes straight through; `in` has no output and reports
    // invalid_argument.
    [[nodiscard]] basic::Status write(std::string_view text);

    // Forces the transport to flush.  `out` first writes its buffer; `err`
    // flushes the console; `in` reports invalid_argument.
    [[nodiscard]] basic::Status flush();

    // One byte of input.  end_of_input the first time the transport ends
    // is not yet sticky -- a token or line already begun completes with it
    // -- and the caller that has nothing to return makes it sticky with
    // end_input().  Every later call reports the sticky end.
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
    friend basic::Status detail::extract_token(Stream& s, basic::String& token);
    friend void detail::record_extraction_failure(Stream& s, basic::Status status);

    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    // implementation details
    basic::Status flush_text(std::string_view text);
    basic::Status fill_pending();
    // Reads a whitespace-delimited token into out_text.  On success the
    // trailing whitespace is left in the stream so a later clear_input
    // discards only the rest of the current line.  On failure the token is
    // consumed and a plain status is returned; a device failure is returned
    // unchanged.  A zero-byte Ok read from the transport is "nothing ready
    // yet", not an end-of-input: the read reports timeout, retains the
    // partial token, and leaves the stream usable — a later call resumes it.
    basic::Status read_token(basic::String& out_text);
    // Sets a recoverable failure state (as extraction failure requires);
    // cleared by clear_input.
    void set_recoverable_state(basic::StatusCode code);
    // Consumes the rest of the current token, leaving the first whitespace
    // unconsumed so a later clear_input discards only the rest of the line.
    void consume_rest_of_token();
    // Consumes bytes up to (and including) the next newline, swallowing
    // failures.  Used for an overlong line.
    void consume_rest_of_line();
    // Retains the partial token/line so a retry resumes it after the
    // transport answers "nothing ready".
    void stash_partial_token(const basic::String& text);
    // Records the sticky end_of_input and returns it.
    basic::Status end_input();
    // read_byte, with an end of input made sticky at once: for a read that
    // has collected nothing it could complete.
    basic::Status read_byte_or_end(char& c);
    bool ensure_initialized();

    // `out`'s buffer.
    char buffer_[output_buffer_capacity]{};
    int buffer_len_ = 0;

    // `in`'s pending input + fail state.
    char pending_[input_capacity]{};
    int pending_len_ = 0;
    int pending_pos_ = 0;
    // A partial token/line retained across a "nothing ready" stop.  The
    // transport is allowed to answer Ok with zero bytes at any time — a live
    // consumer is not supposed to see a truncated token.  When the token
    // completes or the line is discarded, the stash is empty.
    char token_remainder_[remainder_capacity]{};
    int token_remainder_len_ = 0;
    // A \r read_line has seen but not yet decided on: dropped if a \n
    // follows (spec 18.4), kept as content otherwise.  Retained with the
    // partial line across a "nothing ready" stop.
    bool pending_cr_ = false;
    // The transport reported EndOfInput; the pending bytes are all there is.
    bool input_ended_ = false;
    enum class FailState { ok, format, sticky };
    FailState fail_state_ = FailState::ok;
    basic::Status sticky_status_ = basic::Status{};
};

// The insertion set — the only place the streams format (spec 18.2).
// Insertion is sticky: once a stream fails, later insertions are discarded.
// Spec 6.3: direct insertion of a string literal writes its full extent,
// interior zeros included.  This template is the stream counterpart of
// basic::String's literal constructor and is recorded with it in
// docs/modules-c++20.mdy, "Known non-conformance": a const char* parameter
// would stop at the first zero.
template <std::size_t N>
Stream& operator<<(Stream& s, const char (&text)[N]) {
    static_cast<void>(s.write(std::string_view(text, N - 1)));
    return s;
}
Stream& operator<<(Stream& s, const basic::String& text);
Stream& operator<<(Stream& s, int value);
Stream& operator<<(Stream& s, basic::byte value);
Stream& operator<<(Stream& s, char value);
Stream& operator<<(Stream& s, bool value);
Stream& operator<<(Stream& s, basic::StatusCode code);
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

// Clears a recoverable failure state (format, capacity) and discards the
// rest of the current line (spec 18.7), drawing more bytes from the
// transport as needed.  A sticky device error is reported unchanged and is
// not cleared.  A "nothing ready" stop has no failed state: the call does
// not discard the retained partial token — it reports success and the
// stream stays usable.
basic::Status clear_input(Stream& s);

// The five input functions (spec 18.4).  Each takes the input stream and
// returns a result; a bad token is consumed and leaves no failed state —
// the stream stays usable (only extraction, `>>`, leaves `in` in a failed
// state until `clear_input`).  A zero-byte Ok read is "nothing ready yet":
// the read reports timeout, retains the partial token/line and leaves the
// stream usable.  A device error is sticky.
basic::IntResult read_int(Stream& s);
basic::ByteResult read_byte(Stream& s);
basic::CharResult read_char(Stream& s);
basic::StringResult read_word(Stream& s);
basic::StringResult read_line(Stream& s);

}  // namespace basic::stdio
