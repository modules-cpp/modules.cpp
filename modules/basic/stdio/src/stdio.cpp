// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

module basic.stdio;

// The bodies live here. The transport is mm.stdio's Console (write/read/
// flush); buffering, formatting, and the sticky/recoverable state machine
// are basic.stdio's own.

namespace basic::stdio {

namespace {

// The decimal rendering of an int into out; false on overflow.
bool render_int(int value, char* out, int capacity) {
    char digits[16];
    int count = 0;
    unsigned int magnitude = value < 0 ? 0u - static_cast<unsigned int>(value)
                                       : static_cast<unsigned int>(value);
    do {
        digits[count++] = static_cast<char>('0' + static_cast<int>(magnitude % 10u));
        magnitude /= 10u;
    } while (magnitude != 0u);
    if (count + (value < 0 ? 1 : 0) + 1 > capacity) return false;
    int at = 0;
    if (value < 0) out[at++] = '-';
    while (count > 0) out[at++] = digits[--count];
    out[at] = '\0';
    return true;
}

basic::Status console_status(mm::stdio::Status status) {
    if (status == mm::stdio::Status::Ok) return basic::success();
    if (status == mm::stdio::Status::EndOfInput)
        return basic::Status(basic::StatusCode::end_of_input);
    return status == mm::stdio::Status::NotInitialized
               ? basic::Status(basic::StatusCode::unsupported)
               : basic::Status(basic::StatusCode::io_error);
}

}  // namespace

// ---------------------------------------------------------------------------
// Stream
// ---------------------------------------------------------------------------

bool Stream::ensure_initialized() {
    auto& console = mm::stdio::selected_console();
    const auto status = console.initialize();
    return status == mm::stdio::Status::Ok;
}

basic::Status Stream::write(std::string_view text) {
    if (kind_ == StreamKind::in) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    // Insertion failure is sticky: later insertions are discarded.
    if (fail_state_ == FailState::sticky) {
        return sticky_status_;
    }
    if (!ensure_initialized()) {
        fail_state_ = FailState::sticky;
        sticky_status_ = basic::Status(basic::StatusCode::unsupported);
        return sticky_status_;
    }
    if (kind_ == StreamKind::err) {
        // unbuffered: straight to the transport
        auto status = flush_text(text);
        if (!status.ok()) {
            fail_state_ = FailState::sticky;
            sticky_status_ = status;
        }
        return status;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (buffer_len_ >= output_buffer_capacity) {
            const auto status = flush();
            if (!status.ok()) return status;
        }
        buffer_[buffer_len_++] = text[i];
    }
    return basic::success();
}

basic::Status Stream::flush_text(std::string_view text) {
    auto& console = mm::stdio::selected_console();
    const std::span<const std::byte> bytes{
        reinterpret_cast<const std::byte*>(text.data()), text.size()};
    std::size_t written = 0;
    const auto status = console.write(bytes, written);
    auto result = console_status(status);
    if (!result.ok()) return result;
    // A transport that accepted fewer bytes than asked for has not
    // delivered the text: that is an output failure, not a success.
    if (written != text.size()) {
        return basic::Status(basic::StatusCode::io_error);
    }
    return basic::success();
}

basic::Status Stream::flush() {
    if (kind_ == StreamKind::in) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (fail_state_ == FailState::sticky) {
        return sticky_status_;
    }
    if (!ensure_initialized()) {
        fail_state_ = FailState::sticky;
        sticky_status_ = basic::Status(basic::StatusCode::unsupported);
        return sticky_status_;
    }
    if (kind_ == StreamKind::err) {
        auto& console = mm::stdio::selected_console();
        const auto status = console_status(console.flush());
        if (!status.ok()) {
            fail_state_ = FailState::sticky;
            sticky_status_ = status;
        }
        return status;
    }
    if (buffer_len_ > 0) {
        const auto status = flush_text(std::string_view(buffer_, buffer_len_));
        if (!status.ok()) {
            fail_state_ = FailState::sticky;
            sticky_status_ = status;
            return status;
        }
        buffer_len_ = 0;
    }
    auto& console = mm::stdio::selected_console();
    const auto status = console_status(console.flush());
    if (!status.ok()) {
        fail_state_ = FailState::sticky;
        sticky_status_ = status;
    }
    return status;
}

basic::Status Stream::fill_pending() {
    if (fail_state_ == FailState::sticky) {
        return sticky_status_;
    }
    if (!ensure_initialized()) {
        return basic::Status(basic::StatusCode::unsupported);
    }
    auto& console = mm::stdio::selected_console();
    const std::span<std::byte> into{reinterpret_cast<std::byte*>(pending_),
                                     static_cast<std::size_t>(input_capacity)};
    std::size_t count = 0;
    auto status = console.read(into, count);
    if (status == mm::stdio::Status::Ok && count == 0 && input_wait_ms > 0) {
        // Nothing ready: a console that can wait is asked to, once and
        // bounded, and read again.  One that cannot answers Unsupported and
        // the stream falls back to the honest try-again below.
        const auto waited =
            console.wait_readable(static_cast<std::uint32_t>(input_wait_ms));
        if (waited == mm::stdio::Status::Ok) {
            status = console.read(into, count);
        } else if (waited != mm::stdio::Status::Unsupported &&
                   waited != mm::stdio::Status::Timeout) {
            return console_status(waited);
        }
    }
    if (status != mm::stdio::Status::Ok) {
        return console_status(status);
    }
    if (count == 0) {
        // "Nothing ready yet": the transport answered Ok with zero bytes.
        // The stream keeps whatever it already holds and reports the honest
        // try-again failure — it is not an end-of-input.
        return basic::Status(basic::StatusCode::timeout);
    }
    pending_len_ = static_cast<int>(count);
    pending_pos_ = 0;
    return basic::success();
}

basic::Status Stream::read_byte(char& c) {
    if (kind_ != StreamKind::in) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (fail_state_ == FailState::sticky) {
        return sticky_status_;
    }
    if (fail_state_ == FailState::format) {
        return sticky_status_;
    }
    if (pending_pos_ >= pending_len_) {
        // Every pending byte has been read: an ended input has no more.
        if (input_ended_) return end_input();
        const auto status = fill_pending();
        if (!status.ok()) {
            if (status.code() == basic::StatusCode::timeout) {
                // "Nothing ready yet": a try-again that is not sticky, not
                // a failure of the stream.
                return status;
            }
            if (status.code() == basic::StatusCode::end_of_input) {
                // Not sticky yet: a token or line already begun completes
                // with the end, and the next read makes it sticky.
                input_ended_ = true;
                return status;
            }
            // A device-level failure records sticky state: later reads
            // report the same status.
            fail_state_ = FailState::sticky;
            sticky_status_ = status;
            return status;
        }
    }
    c = pending_[pending_pos_++];
    return basic::success();
}

basic::Status Stream::end_input() {
    input_ended_ = true;
    fail_state_ = FailState::sticky;
    sticky_status_ = basic::Status(basic::StatusCode::end_of_input);
    return sticky_status_;
}

basic::Status Stream::read_byte_or_end(char& c) {
    const auto status = read_byte(c);
    if (status.code() == basic::StatusCode::end_of_input &&
        fail_state_ != FailState::sticky)
        return end_input();
    return status;
}

// Consumes the rest of the current token, swallowing later failures.  Used
// when a token is too long for basic::String: the spec requires the
// offending token to be consumed.
void Stream::consume_rest_of_token() {
    char c;
    while (true) {
        const auto st = read_byte(c);
        if (!st.ok()) return;
        if (basic::is_space(c)) {
            // Leave the whitespace unconsumed, so a later clear_input
            // discards only the rest of the line, not the next one.
            pending_pos_ -= 1;
            return;
        }
    }
}

void Stream::consume_rest_of_line() {
    pending_cr_ = false;
    char c;
    while (true) {
        const auto st = read_byte(c);
        if (!st.ok()) return;
        if (c == '\n') return;
    }
}

void Stream::stash_partial_token(const basic::String& text) {
    // A String never exceeds string_capacity, which is remainder_capacity.
    token_remainder_len_ = text.length() < remainder_capacity ? text.length()
                                                               : remainder_capacity;
    for (int i = 0; i < token_remainder_len_; ++i) {
        token_remainder_[i] = basic::detail::data(text)[i];
    }
}

// Reads a whitespace-delimited token into out_text.
// - ok: token read (well-formed, fits)
// - failure: the token is consumed and a plain status is returned; a sticky
//   (end of input, device) failure is sticky and is returned unchanged.
// Returns success or a failure status; the caller treats any failure as the
// read result's status.
basic::Status Stream::read_token(basic::String& out_text) {
    out_text = "";
    // Resume a partial token retained from an earlier "nothing ready" stop.
    bool resumed = false;
    if (token_remainder_len_ > 0) {
        for (int i = 0; i < token_remainder_len_; ++i) {
            if (!out_text.append(token_remainder_[i]).ok()) {
                token_remainder_len_ = 0;
                consume_rest_of_token();
                return basic::Status(basic::StatusCode::capacity);
            }
        }
        token_remainder_len_ = 0;
        resumed = true;
    }
    char c;
    if (!resumed) {
        // skip leading whitespace and take the first token char; with
        // nothing collected, an end of input is the sticky end at once
        while (true) {
            const auto status = read_byte_or_end(c);
            if (!status.ok()) return status;
            if (basic::is_space(c)) continue;
            if (!out_text.append(c).ok()) {
                consume_rest_of_token();
                return basic::Status(basic::StatusCode::capacity);
            }
            break;
        }
    }
    while (true) {
        const auto status = read_byte(c);
        if (status.code() == basic::StatusCode::end_of_input && !out_text.is_empty() &&
            fail_state_ != FailState::sticky) {
            // The input ended right after the token: the end completes it,
            // and the next read reports the sticky end_of_input.
            return basic::success();
        }
        if (!status.ok()) {
            // The token is unfinished — the transport answered "nothing
            // ready yet" (or a device error, or any other failure).  Retain
            // the partial token so a later call resumes it; do not complete
            // it.  A sticky device failure stays sticky; a try-again stop
            // is not a stream failure.
            if (!out_text.is_empty()) {
                stash_partial_token(out_text);
            }
            return status;
        }
        if (basic::is_space(c)) {
            // Stop before the whitespace: leave it in the stream so a later
            // clear_input discards only the rest of the bad line, not the
            // line that follows the bad token.
            pending_pos_ -= 1;
            return basic::success();
        }
        if (!out_text.append(c).ok()) {
            consume_rest_of_token();
            return basic::Status(basic::StatusCode::capacity);
        }
    }
}

// ---------------------------------------------------------------------------
// the three streams
// ---------------------------------------------------------------------------

// Spec 1.7: the singletons have static initialization.
constinit Stream out(StreamKind::out);
constinit Stream err(StreamKind::err);
constinit Stream in(StreamKind::in);

constinit const Endl endl{};

// ---------------------------------------------------------------------------
// clear_input
// ---------------------------------------------------------------------------

basic::Status clear_input(Stream& s) {
    if (s.kind_ != StreamKind::in) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    // A sticky device error is reported unchanged and is not cleared.
    if (s.fail_state_ == Stream::FailState::sticky) {
        return s.sticky_status_;
    }
    if (s.fail_state_ == Stream::FailState::format) {
        // Discard the rest of the current line, drawing more bytes from the
        // transport until the newline is found.  A line the transport has
        // not completed yet leaves the failed state in place and is reported.
        while (true) {
            int newline = -1;
            for (int i = s.pending_pos_; i < s.pending_len_; ++i) {
                if (s.pending_[i] == '\n') {
                    newline = i;
                    break;
                }
            }
            if (newline >= 0) {
                const int keep = s.pending_len_ - (newline + 1);
                for (int i = 0; i < keep; ++i) {
                    s.pending_[i] = s.pending_[newline + 1 + i];
                }
                s.pending_len_ = keep;
                s.pending_pos_ = 0;
                s.token_remainder_len_ = 0;
                s.pending_cr_ = false;
                s.fail_state_ = Stream::FailState::ok;
                s.sticky_status_ = basic::Status{};
                return basic::success();
            }
            // An ended input ends the current line too: the rest of it is
            // what is pending, so discarding it completes the recovery, and
            // the next read reports the sticky end_of_input.
            const auto fill_status = s.input_ended_
                                   ? basic::Status(basic::StatusCode::end_of_input)
                                   : s.fill_pending();
            if (fill_status.code() == basic::StatusCode::end_of_input) {
                s.input_ended_ = true;
                s.pending_len_ = 0;
                s.pending_pos_ = 0;
                s.token_remainder_len_ = 0;
                s.pending_cr_ = false;
                s.fail_state_ = Stream::FailState::ok;
                s.sticky_status_ = basic::Status{};
                return basic::success();
            }
            if (!fill_status.ok()) {
                if (fill_status.code() != basic::StatusCode::timeout) {
                    // A device error while discarding is sticky (spec
                    // 18.7): it replaces the recoverable state.
                    s.fail_state_ = Stream::FailState::sticky;
                    s.sticky_status_ = fill_status;
                }
                // Otherwise the line is unfinished: keep the failed state
                // so the caller can retry after more bytes arrive.
                return fill_status;
            }
        }
    }
    return basic::success();
}

// ---------------------------------------------------------------------------
// status
// ---------------------------------------------------------------------------

basic::Status status(Stream& s) {
    if (s.kind_ == StreamKind::in) {
        if (s.fail_state_ == Stream::FailState::sticky) {
            return s.sticky_status_;
        }
        if (s.fail_state_ == Stream::FailState::format) {
            return s.sticky_status_;
        }
        return basic::success();
    }
    if (s.fail_state_ == Stream::FailState::sticky) {
        return s.sticky_status_;
    }
    return basic::success();
}

// ---------------------------------------------------------------------------
// insertion
// ---------------------------------------------------------------------------

Stream& operator<<(Stream& s, const basic::String& text) {
    static_cast<void>(s.write(std::string_view(basic::detail::data(text), text.length())));
    return s;
}

Stream& operator<<(Stream& s, int value) {
    char text[32];
    if (render_int(value, text, sizeof(text))) {
        static_cast<void>(s.write(text));
    }
    return s;
}

Stream& operator<<(Stream& s, basic::byte value) {
    char text[16];
    if (render_int(static_cast<int>(value), text, sizeof(text))) {
        static_cast<void>(s.write(text));
    }
    return s;
}

Stream& operator<<(Stream& s, char value) {
    static_cast<void>(s.write(std::string_view(&value, 1)));
    return s;
}

Stream& operator<<(Stream& s, bool value) {
    static_cast<void>(s.write(value ? "true" : "false"));
    return s;
}

Stream& operator<<(Stream& s, basic::StatusCode code) {
    static_cast<void>(s.write(basic::detail::code_name(code)));
    return s;
}

Stream& operator<<(Stream& s, basic::Status status) {
    static_cast<void>(s.write(basic::detail::code_name(status.code())));
    return s;
}

Stream& operator<<(Stream& s, const basic::IntResult& result) {
    if (!result.ok()) {
        static_cast<void>(s.write(basic::detail::code_name(result.status().code())));
        return s;
    }
    char text[32];
    if (render_int(result.value(), text, sizeof(text))) {
        static_cast<void>(s.write(text));
    }
    return s;
}

Stream& operator<<(Stream& s, const basic::ByteResult& result) {
    if (!result.ok()) {
        static_cast<void>(s.write(basic::detail::code_name(result.status().code())));
        return s;
    }
    char text[16];
    if (render_int(static_cast<int>(result.value()), text, sizeof(text))) {
        static_cast<void>(s.write(text));
    }
    return s;
}

Stream& operator<<(Stream& s, const basic::CharResult& result) {
    if (!result.ok()) {
        static_cast<void>(s.write(basic::detail::code_name(result.status().code())));
        return s;
    }
    const char c = result.value();
    static_cast<void>(s.write(std::string_view(&c, 1)));
    return s;
}

Stream& operator<<(Stream& s, const basic::StringResult& result) {
    if (!result.ok()) {
        static_cast<void>(s.write(basic::detail::code_name(result.status().code())));
        return s;
    }
    static_cast<void>(s.write(std::string_view(basic::detail::data(result.value()), result.value().length())));
    return s;
}

Stream& operator<<(Stream& s, Endl) {
    static_cast<void>(s.write("\n"));
    static_cast<void>(s.flush());
    return s;
}

// ---------------------------------------------------------------------------
// extraction
// ---------------------------------------------------------------------------

void Stream::set_recoverable_state(basic::StatusCode code) {
    fail_state_ = FailState::format;
    sticky_status_ = basic::Status(code);
}

Stream& operator>>(Stream& s, int& value) {
    if (s.kind_ != StreamKind::in) return s;
    basic::String token;
    const auto st = s.read_token(token);
    if (!st.ok()) {
        // A "nothing ready" stop is not a format failure: the stream stays
        // usable and the partial token is retained.
        if (st.code() != basic::StatusCode::timeout &&
            s.fail_state_ != Stream::FailState::sticky) {
            s.set_recoverable_state(st.code());
        }
        return s;
    }
    const auto result = basic::parse_int(token);
    if (!result.ok()) {
        s.set_recoverable_state(result.status().code());
        return s;
    }
    value = result.value();
    return s;
}

Stream& operator>>(Stream& s, basic::byte& value) {
    if (s.kind_ != StreamKind::in) return s;
    basic::String token;
    const auto st = s.read_token(token);
    if (!st.ok()) {
        if (st.code() != basic::StatusCode::timeout &&
            s.fail_state_ != Stream::FailState::sticky) {
            s.set_recoverable_state(st.code());
        }
        return s;
    }
    const auto result = basic::parse_int(token);
    if (!result.ok()) {
        s.set_recoverable_state(result.status().code());
        return s;
    }
    const int raw = result.value();
    if (raw < 0 || raw > 255) {
        s.set_recoverable_state(basic::StatusCode::range);
        return s;
    }
    value = static_cast<basic::byte>(raw);
    return s;
}

Stream& operator>>(Stream& s, char& value) {
    if (s.kind_ != StreamKind::in) return s;
    char c = 0;
    const auto st = s.read_byte_or_end(c);
    if (!st.ok()) {
        if (st.code() != basic::StatusCode::timeout &&
            s.fail_state_ != Stream::FailState::sticky) {
            s.set_recoverable_state(st.code());
        }
        return s;
    }
    value = c;
    return s;
}

Stream& operator>>(Stream& s, basic::String& value) {
    if (s.kind_ != StreamKind::in) return s;
    basic::String token;
    const auto st = s.read_token(token);
    if (!st.ok()) {
        if (st.code() != basic::StatusCode::timeout &&
            s.fail_state_ != Stream::FailState::sticky) {
            s.set_recoverable_state(st.code());
        }
        return s;
    }
    value = token;
    return s;
}

namespace detail {

basic::Status extract_token(Stream& s, basic::String& token) {
    if (s.kind_ != StreamKind::in) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    return s.read_token(token);
}

void record_extraction_failure(Stream& s, basic::Status status) {
    // As the built-in extractions: a "nothing ready" stop is not a failure,
    // and a sticky failure stays as it is.
    if (status.code() != basic::StatusCode::timeout &&
        s.fail_state_ != Stream::FailState::sticky) {
        s.set_recoverable_state(status.code());
    }
}

}  // namespace detail

// ---------------------------------------------------------------------------
// the input functions (spec 18.4)
// ---------------------------------------------------------------------------

basic::IntResult read_int(Stream& s) {
    if (s.kind_ != StreamKind::in) {
        return basic::IntResult::failed(basic::StatusCode::invalid_argument);
    }
    basic::String token;
    const auto st = s.read_token(token);
    if (!st.ok()) {
        return basic::IntResult::failed(st.code());
    }
    const auto result = basic::parse_int(token);
    if (!result.ok()) {
        return basic::IntResult::failed(result.status().code());
    }
    return basic::IntResult::with(result.value());
}

basic::ByteResult read_byte(Stream& s) {
    if (s.kind_ != StreamKind::in) {
        return basic::ByteResult::failed(basic::StatusCode::invalid_argument);
    }
    basic::String token;
    const auto st = s.read_token(token);
    if (!st.ok()) {
        return basic::ByteResult::failed(st.code());
    }
    const auto result = basic::parse_int(token);
    if (!result.ok()) {
        return basic::ByteResult::failed(result.status().code());
    }
    const int raw = result.value();
    if (raw < 0 || raw > 255) {
        return basic::ByteResult::failed(basic::StatusCode::range);
    }
    return basic::ByteResult::with(static_cast<basic::byte>(raw));
}

basic::CharResult read_char(Stream& s) {
    if (s.kind_ != StreamKind::in) {
        return basic::CharResult::failed(basic::StatusCode::invalid_argument);
    }
    char c = 0;
    const auto st = s.read_byte_or_end(c);
    if (!st.ok()) {
        return basic::CharResult::failed(st.code());
    }
    return basic::CharResult::with(c);
}

basic::StringResult read_word(Stream& s) {
    if (s.kind_ != StreamKind::in) {
        return basic::StringResult::failed(basic::StatusCode::invalid_argument);
    }
    basic::String token;
    const auto st = s.read_token(token);
    if (!st.ok()) {
        return basic::StringResult::failed(st.code());
    }
    return basic::StringResult::with(token);
}

basic::StringResult read_line(Stream& s) {
    if (s.kind_ != StreamKind::in) {
        return basic::StringResult::failed(basic::StatusCode::invalid_argument);
    }
    basic::String out;
    // Resume a partial line retained from an earlier "nothing ready" stop.
    if (s.token_remainder_len_ > 0) {
        for (int i = 0; i < s.token_remainder_len_; ++i) {
            if (!out.append(s.token_remainder_[i]).ok()) {
                s.token_remainder_len_ = 0;
                s.consume_rest_of_line();
                return basic::StringResult::failed(basic::StatusCode::capacity);
            }
        }
        s.token_remainder_len_ = 0;
    }
    char c;
    while (true) {
        const auto status = s.read_byte(c);
        if (status.code() == basic::StatusCode::end_of_input &&
            s.fail_state_ != Stream::FailState::sticky) {
            // Spec 18.4: a last line with no \n is returned as a line; with
            // no characters left the result is end_of_input, sticky.
            if (out.is_empty() && !s.pending_cr_) {
                return basic::StringResult::failed(s.end_input().code());
            }
            if (s.pending_cr_) {
                s.pending_cr_ = false;
                if (!out.append('\r').ok()) {
                    return basic::StringResult::failed(basic::StatusCode::capacity);
                }
            }
            return basic::StringResult::with(out);
        }
        if (!status.ok()) {
            // The line is unfinished: retain the partial line (and any
            // undecided \r) so a later call resumes it, and report the
            // honest failure.  A device error is sticky and is reported
            // unchanged.
            if (!out.is_empty()) {
                s.stash_partial_token(out);
            }
            return basic::StringResult::failed(status.code());
        }
        if (c == '\n') {
            // Spec 18.4: a \r immediately before the \n is removed.
            s.pending_cr_ = false;
            return basic::StringResult::with(out);
        }
        if (s.pending_cr_) {
            // The \r was not followed by \n: it is content.
            s.pending_cr_ = false;
            if (!out.append('\r').ok()) {
                s.consume_rest_of_line();
                return basic::StringResult::failed(basic::StatusCode::capacity);
            }
        }
        if (c == '\r') {
            s.pending_cr_ = true;
            continue;
        }
        if (!out.append(c).ok()) {
            // a line past the capacity is consumed and reported.
            s.consume_rest_of_line();
            return basic::StringResult::failed(basic::StatusCode::capacity);
        }
    }
}

// ---------------------------------------------------------------------------
// the termination and registration glue
// ---------------------------------------------------------------------------

namespace {

void normal_exit_check() {
    auto st = status(out);
    if (st.ok()) st = out.flush();
    if (!st.ok()) {
        // Spec 18.5: flush err ignoring failure, then an unbuffered
        // diagnostic, then exit with output_error_status.
        static_cast<void>(err.flush());
        char buffer[256];
        const int length = std::snprintf(buffer, sizeof(buffer),
                                         "basic: output error: %s\n",
                                         basic::detail::code_name(st.code()));
        if (length > 0 && length < static_cast<int>(sizeof(buffer))) {
            basic::runtime::write_stderr(buffer, length);
        }
        std::_Exit(basic::output_error_status);
    }
}

struct Registration {
    Registration() {
        // Spec 16.1: register the flush that fail() calls on a runtime error.
        basic::runtime::register_flush([]() {
            static_cast<void>(out.flush());
            static_cast<void>(err.flush());
        });
        // Spec 18.5: the normal-exit output check.
        std::atexit(&normal_exit_check);
    }
};

static const Registration registration{};

}  // namespace

}  // namespace basic::stdio
