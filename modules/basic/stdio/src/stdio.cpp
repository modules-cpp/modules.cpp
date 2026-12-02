// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

module basic.stdio;

// The bodies live here. The transport is mm.stdio's Console (write/read/flush);
// buffering, formatting, and the sticky/recoverable state machine are
// basic.stdio's own.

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
    if (count + (value < 0 ? 1 : 0) > capacity) return false;
    int at = 0;
    if (value < 0) out[at++] = '-';
    while (count > 0) out[at++] = digits[--count];
    out[at] = '\0';
    return true;
}

basic::Status console_status(mm::stdio::Status status) {
    if (status == mm::stdio::Status::Ok) return basic::success();
    return status == mm::stdio::Status::NotInitialized
               ? basic::Status(basic::StatusCode::unsupported)
               : basic::Status(basic::StatusCode::io_error);
}

}  // namespace

// ---------------------------------------------------------------------------
// Stream
// ---------------------------------------------------------------------------

Stream::Stream(StreamKind kind) : kind_(kind) {}

bool Stream::ensure_initialized() {
    auto& console = mm::stdio::selected_console();
    const auto status = console.initialize();
    return status == mm::stdio::Status::Ok;
}

basic::Status Stream::write(std::string_view text) {
    if (kind_ == StreamKind::in) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (!ensure_initialized()) {
        return basic::Status(basic::StatusCode::unsupported);
    }
    if (kind_ == StreamKind::err) {
        // unbuffered: straight to the transport
        return flush_text(text);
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
    return console_status(status);
}

basic::Status Stream::flush() {
    if (kind_ == StreamKind::in) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (!ensure_initialized()) {
        return basic::Status(basic::StatusCode::unsupported);
    }
    if (kind_ == StreamKind::err) {
        auto& console = mm::stdio::selected_console();
        return console_status(console.flush());
    }
    if (buffer_len_ > 0) {
        const auto status = flush_text(std::string_view(buffer_, buffer_len_));
        if (!status.ok()) return status;
        buffer_len_ = 0;
    }
    auto& console = mm::stdio::selected_console();
    return console_status(console.flush());
}

basic::Status Stream::fill_pending() {
    if (!ensure_initialized()) {
        return basic::Status(basic::StatusCode::unsupported);
    }
    auto& console = mm::stdio::selected_console();
    const std::span<std::byte> into{reinterpret_cast<std::byte*>(pending_),
                                    static_cast<std::size_t>(input_capacity)};
    std::size_t count = 0;
    const auto status = console.read(into, count);
    if (status != mm::stdio::Status::Ok) {
        return console_status(status);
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
        return basic::Status(basic::StatusCode::format);
    }
    if (pending_pos_ >= pending_len_) {
        const auto status = fill_pending();
        if (!status.ok()) {
            fail_state_ = FailState::sticky;
            sticky_status_ = status;
            return status;
        }
        if (pending_len_ == 0) {
            return basic::Status(basic::StatusCode::end_of_input);
        }
    }
    c = pending_[pending_pos_++];
    return basic::success();
}

bool Stream::read_token(basic::String& out_text) {
    out_text = "";
    char c;
    // skip leading whitespace and take the first token char
    while (true) {
        const auto status = read_byte(c);
        if (!status.ok()) return false;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
        if (!out_text.append(c).ok()) {
            fail_state_ = FailState::format;
            return false;
        }
        break;
    }
    while (true) {
        const auto status = read_byte(c);
        if (!status.ok()) return false;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') return true;
        if (!out_text.append(c).ok()) {
            fail_state_ = FailState::format;
            return false;
        }
    }
}

// ---------------------------------------------------------------------------
// the three streams
// ---------------------------------------------------------------------------

Stream out(StreamKind::out);
Stream err(StreamKind::err);
Stream in(StreamKind::in);

const Endl endl{};

// ---------------------------------------------------------------------------
// clear_input
// ---------------------------------------------------------------------------

void clear_input() {
    in.pending_pos_ = 0;
    in.pending_len_ = 0;
    in.fail_state_ = Stream::FailState::ok;
    in.sticky_status_ = basic::Status{};
}

// ---------------------------------------------------------------------------
// insertion
// ---------------------------------------------------------------------------

Stream& operator<<(Stream& s, const char* text) {
    if (text != nullptr) static_cast<void>(s.write(text));
    return s;
}

Stream& operator<<(Stream& s, const basic::String& text) {
    static_cast<void>(s.write(std::string_view(text.data(), text.length())));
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

Stream& operator<<(Stream& s, basic::Status status) {
    static_cast<void>(s.write(basic::description(status.code())));
    return s;
}

Stream& operator<<(Stream& s, const basic::IntResult& result) {
    if (!result.ok()) {
        static_cast<void>(s.write(basic::description(result.status().code())));
        return s;
    }
    char text[32];
    if (render_int(result.value(), text, sizeof(text))) {
        static_cast<void>(s.write(text));
    }
    return s;
}

Stream& operator<<(Stream& s, Endl) {
    static_cast<void>(s.write("\n"));
    static_cast<void>(s.flush());
    return s;
}

// ---------------------------------------------------------------------------
// the five read functions
// ---------------------------------------------------------------------------

basic::Status read_line(basic::String& out_text) {
    out_text = "";
    char c;
    while (true) {
        const auto status = in.read_byte(c);
        if (!status.ok()) {
            if (out_text.is_empty()) {
                return basic::Status(basic::StatusCode::end_of_input);
            }
            return status;
        }
        if (c == '\n') {
            return basic::success();
        }
        if (!out_text.append(c).ok()) {
            in.fail_state_ = Stream::FailState::format;
            in.pending_pos_--;  // re-offer the byte that didn't fit
            return basic::Status(basic::StatusCode::capacity);
        }
    }
}

basic::Status read_int(int& value) {
    basic::String token;
    if (!in.read_token(token)) {
        if (in.fail_state_ == Stream::FailState::format)
            return basic::Status(basic::StatusCode::format);
        return in.sticky_status_.ok()
                   ? basic::Status(basic::StatusCode::end_of_input)
                   : in.sticky_status_;
    }
    const auto result = basic::parse_int(token);
    if (!result.ok()) {
        in.fail_state_ = Stream::FailState::format;
        return basic::Status(basic::StatusCode::format);
    }
    value = result.value();
    return basic::success();
}

basic::Status read_byte(basic::byte& value) {
    int raw = 0;
    const auto status = read_int(raw);
    if (!status.ok()) return status;
    if (raw < 0 || raw > 255) {
        in.fail_state_ = Stream::FailState::format;
        return basic::Status(basic::StatusCode::range);
    }
    value = static_cast<basic::byte>(raw);
    return basic::success();
}

basic::Status read_char(char& value) {
    return in.read_byte(value);
}

basic::Status read_bool(bool& value) {
    basic::String token;
    if (!in.read_token(token)) {
        if (in.fail_state_ == Stream::FailState::format)
            return basic::Status(basic::StatusCode::format);
        return in.sticky_status_.ok()
                   ? basic::Status(basic::StatusCode::end_of_input)
                   : in.sticky_status_;
    }
    const auto text = std::string_view(token.data(), token.length());
    if (text == "true" || text == "1") {
        value = true;
        return basic::success();
    }
    if (text == "false" || text == "0") {
        value = false;
        return basic::success();
    }
    in.fail_state_ = Stream::FailState::format;
    return basic::Status(basic::StatusCode::format);
}

// ---------------------------------------------------------------------------
// extraction
// ---------------------------------------------------------------------------

Stream& operator>>(Stream& s, int& value) {
    if (s.kind_ != StreamKind::in) return s;
    static_cast<void>(read_int(value));
    return s;
}

Stream& operator>>(Stream& s, basic::byte& value) {
    if (s.kind_ != StreamKind::in) return s;
    static_cast<void>(read_byte(value));
    return s;
}

Stream& operator>>(Stream& s, char& value) {
    if (s.kind_ != StreamKind::in) return s;
    static_cast<void>(read_char(value));
    return s;
}

Stream& operator>>(Stream& s, bool& value) {
    if (s.kind_ != StreamKind::in) return s;
    static_cast<void>(read_bool(value));
    return s;
}

}  // namespace basic::stdio
