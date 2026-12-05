// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// A stand-in console whose far end has a bounded appetite — a bounded far end
// is what makes the stream discipline observable: overflow of the buffer,
// a reader that stops reading, and a transport error are all visible.
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import mm.stdio;
import mm.test;
import basic;
import basic.config;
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
        auto count = data.size() < static_cast<std::size_t>(room)
                             ? data.size()
                             : static_cast<std::size_t>(room);
        // A transport that accepts fewer bytes than asked for answers Ok
        // with a short write.
        if (short_write && count > short_write_to) count = short_write_to;
        accepted.insert(accepted.end(), data.begin(), data.begin() + count);
        written = count;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status read(std::span<std::byte> data,
                                         std::size_t& count) override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        // The contract: an empty request never establishes the end, and the
        // end comes only once every queued byte has been read.
        if (ended && !data.empty() && consumed == pending.size()) {
            ++read_calls;
            return mm::stdio::Status::EndOfInput;
        }
        const auto available = pending.size() - consumed;
        auto take = data.size() < static_cast<std::size_t>(available)
                         ? data.size()
                         : static_cast<std::size_t>(available);
        if (fill_limit > 0 && take > fill_limit) take = fill_limit;
        for (std::size_t i = 0; i < take; ++i)
            data[i] = pending[consumed + i];
        consumed += take;
        count = take;
        ++read_calls;
        if (forced != mm::stdio::Status::Ok) return forced;
        if (fail_on_read_call >= 0 && read_calls >= static_cast<std::size_t>(fail_on_read_call))
            return mm::stdio::Status::TransportError;
        return mm::stdio::Status::Ok;
    }

    [[nodiscard]] mm::stdio::Status flush() override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        if (forced != mm::stdio::Status::Ok) return forced;
        ++flushes;
        return mm::stdio::Status::Ok;
    }

    // Unsupported unless a case scripts it: Deliver appends `later` (and
    // ends the input when end_later is set) and answers Ok, as bytes
    // arriving during the wait; Timeout answers Timeout.
    enum class Wait { Unsupported, Deliver, Timeout };
    [[nodiscard]] mm::stdio::Status wait_readable(std::uint32_t timeout_ms) override {
        if (!initialized) return mm::stdio::Status::NotInitialized;
        ++wait_calls;
        last_wait_ms = timeout_ms;
        switch (wait) {
            case Wait::Unsupported: return mm::stdio::Status::Unsupported;
            case Wait::Timeout: return mm::stdio::Status::Timeout;
            case Wait::Deliver:
                for (const char c : later) pending.push_back(static_cast<std::byte>(c));
                later.clear();
                if (end_later) ended = true;
                return mm::stdio::Status::Ok;
        }
        return mm::stdio::Status::Unsupported;
    }

    void reset() {
        initialized = false;
        capacity = 1024;
        reader_stopped = false;
        short_write = false;
        short_write_to = 0;
        fill_limit = 0;
        fail_on_read_call = -1;
        read_calls = 0;
        accepted.clear();
        pending.clear();
        consumed = 0;
        flushes = 0;
        forced = mm::stdio::Status::Ok;
        ended = false;
        wait = Wait::Unsupported;
        later.clear();
        end_later = false;
        wait_calls = 0;
        last_wait_ms = 0;
    }

    bool initialized = false;
    bool reader_stopped = false;
    bool short_write = false;
    std::size_t short_write_to = 0;
    std::size_t fill_limit = 0;
    int fail_on_read_call = -1;
    std::size_t read_calls = 0;
    std::size_t capacity = 1024;
    std::vector<std::byte> accepted;
    std::vector<std::byte> pending;
    std::size_t consumed = 0;
    std::size_t flushes = 0;
    mm::stdio::Status forced = mm::stdio::Status::Ok;
    bool ended = false;
    Wait wait = Wait::Unsupported;
    std::string later;
    bool end_later = false;
    std::size_t wait_calls = 0;
    std::uint32_t last_wait_ms = 0;
};

StandConsole stand;

struct Register {
    Register() { mm::stdio::set_console(stand); }
};

const Register registered;

void reset() {
    // Reselected every case: a lane that binds a console provider registers
    // it at static initialization too, and the order of the two registrations
    // is not something a test may rely on.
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

// Append bytes to the queued input without clearing it, simulating a
// transport that is out of bytes for a moment and then delivers more.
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
// the constants
// ---------------------------------------------------------------------------

void constants_are_pinned() {
    expect(output_buffer_capacity == 1024, "output buffer is 1024");
    expect(input_capacity == 1024, "input is 1024");
    static_assert(output_buffer_capacity == 1024);
    static_assert(input_capacity == 1024);
    static_assert(input_wait_ms == basic::config::stdio_input_wait_ms);
    expect(input_wait_ms == 1000, "an idle read waits up to 1000 ms where it can");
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
            << " code=" << basic::StatusCode::not_found
            << " intresult=" << basic::IntResult::with(99)
            << " byte=" << basic::ByteResult::with(static_cast<basic::byte>(3))
            << " charresult=" << basic::CharResult::with('z')
            << " stringresult=" << basic::StringResult::with(basic::String{"w"});
    static_cast<void>(out_ref.flush());
    const std::string text = accepted();
    expect(text.find("int=42") != std::string::npos, "int formats as decimal");
    expect(text.find("char=x") != std::string::npos, "char writes itself");
    expect(text.find("bool=true") != std::string::npos, "bool formats as true/false");
    expect(text.find("byte=7") != std::string::npos, "byte formats as decimal");
    expect(text.find("string=hi") != std::string::npos, "string writes itself");
    expect(text.find("status=ok") != std::string::npos,
           "status writes its code name");
    expect(text.find("code=not_found") != std::string::npos,
           "a status code writes its name");
    expect(text.find("intresult=99") != std::string::npos, "an ok int result writes its value");
    expect(text.find("byte=3") != std::string::npos, "an ok byte result writes its value");
    expect(text.find("charresult=z") != std::string::npos, "an ok char result writes its value");
    expect(text.find("stringresult=w") != std::string::npos, "an ok string result writes its value");
}

void insertion_of_failed_result_writes_description() {
    reset();
    auto& out_ref = out;
    out_ref << "failed=" << basic::IntResult::failed(basic::StatusCode::range);
    static_cast<void>(out_ref.flush());
    expect(accepted().find("failed=range") != std::string::npos,
           "a failed result writes its code name");
}

// ---------------------------------------------------------------------------
// the five input functions
// ---------------------------------------------------------------------------

void read_line_reads_up_to_newline() {
    reset();
    offer_bytes("first\nsecond\n");
    auto first = read_line(in);
    expect(first.ok(), "a line reads");
    expect(first.value().length() == 5 &&
               std::string_view(basic::detail::data(first.value()), first.value().length()) == "first",
           "the first line is exact");
    auto second = read_line(in);
    expect(second.ok(), "the second line reads");
    expect(second.value().length() == 6 &&
               std::string_view(basic::detail::data(second.value()), second.value().length()) == "second",
           "the second line is exact");
    auto third = read_line(in);
    // The transport has produced nothing more: a pause is not an end of
    // input — the read is unfinished and is reported as try-again.
    expect(!third.ok(), "an empty queue is a failure");
    expect(third.status().code() == basic::StatusCode::timeout,
           "the failure is timeout, not end of input");
}

void read_line_resumes_across_a_transport_pause() {
    reset();
    offer_bytes("partial");
    auto first = read_line(in);
    // The transport has produced nothing more, so the partial line is not
    // complete — it is retained and the read reports try-again.
    expect(!first.ok(), "a paused line is not complete");
    expect(first.status().code() == basic::StatusCode::timeout,
           "the failure is timeout, not a partial success");
    // The rest of the line arrives: the stream finishes it, resumed.
    offer_more_bytes(" world\n");
    auto second = read_line(in);
    expect(second.ok(), "the resumed line reads");
    expect(std::string_view(basic::detail::data(second.value()), second.value().length()) == "partial world",
           "the resumed line is exact");
}

void read_line_reports_capacity_on_overlong_line() {
    reset();
    // 1100 chars + newline: past the 1024 limit.
    std::string text(1100, 'a');
    text.push_back('\n');
    reset();
    offer_bytes(text.c_str());
    auto line = read_line(in);
    expect(!line.ok(), "an overlong line is a failure");
    expect(line.status().code() == basic::StatusCode::capacity,
           "the failure is capacity");
}

void read_int_reads_a_token() {
    reset();
    offer_bytes("42 99\n");
    auto first = read_int(in);
    expect(first.ok(), "an int reads");
    expect(first.value() == 42, "the value is exact");
    auto second = read_int(in);
    expect(second.ok(), "the second int reads");
    expect(second.value() == 99, "the second value is exact");
}

void read_int_fails_on_malformed_token() {
    reset();
    offer_bytes("abc\n");
    auto result = read_int(in);
    expect(!result.ok(), "a malformed token is a failure");
    expect(result.status().code() == basic::StatusCode::format, "the failure is format");
}

void read_byte_checks_range() {
    reset();
    offer_bytes("300\n");
    auto result = read_byte(in);
    expect(!result.ok(), "an out-of-range byte is a failure");
    expect(result.status().code() == basic::StatusCode::range, "the failure is range");
    reset();
    offer_bytes("42\n");
    result = read_byte(in);
    expect(result.ok(), "a valid byte reads");
    expect(result.value() == static_cast<basic::byte>(42), "the value is exact");
}

void read_byte_accepts_signed_token_in_range() {
    reset();
    offer_bytes("-1\n");
    auto result = read_byte(in);
    expect(!result.ok(), "a negative byte is a failure");
    expect(result.status().code() == basic::StatusCode::range, "the failure is range");
    reset();
    offer_bytes("255\n");
    result = read_byte(in);
    expect(result.ok(), "the maximum byte reads");
    expect(result.value() == static_cast<basic::byte>(255), "the value is exact");
}

void read_char_reads_one_byte_without_whitespace_skip() {
    reset();
    offer_bytes(" x\n");
    auto result = read_char(in);
    expect(result.ok(), "a char reads");
    expect(result.value() == ' ', "read_char reads the literal byte, not a token");
}

void every_is_space_character_separates_tokens() {
    reset();
    offer_bytes("\v12\f34\n");
    auto first = read_int(in);
    expect(first.ok() && first.value() == 12, "a vertical tab is whitespace");
    auto second = read_int(in);
    expect(second.ok() && second.value() == 34, "a form feed is whitespace");
}

void read_word_reads_a_token() {
    reset();
    offer_bytes("hello world\n");
    auto result = read_word(in);
    expect(result.ok(), "a word reads");
    expect(result.value().length() == 5 &&
               std::string_view(basic::detail::data(result.value()), result.value().length()) == "hello",
           "the word is exact");
}

// ---------------------------------------------------------------------------
// extraction — >> leaves the stream in a failed state until clear_input
// ---------------------------------------------------------------------------

void extraction_leaves_stream_failed_until_cleared() {
    reset();
    offer_bytes("abc\n");
    int value = 0;
    auto& state = in >> value;
    expect(!ok(status(in)), "a malformed extraction leaves the stream failed");
    expect(status(in).code() == basic::StatusCode::format, "the state is format");
    expect(clear_input(in).ok(), "clear_input recovers a format error");
    expect(ok(status(in)), "the stream is clean after clear_input");
}

void extraction_of_string_consumes_token() {
    reset();
    offer_bytes("alpha beta\n");
    basic::String word;
    auto& state = in >> word;
    expect(ok(status(in)), "the extraction succeeds");
    expect(std::string_view(basic::detail::data(word), word.length()) == "alpha", "the word is exact");
}

// ---------------------------------------------------------------------------
// sticky-vs-recoverable
// ---------------------------------------------------------------------------

void format_failure_is_recoverable_via_clear_input() {
    reset();
    offer_bytes("abc\n");
    auto result = read_int(in);
    expect(!result.ok(), "a malformed token fails");
    // read_int is a result-returning read: it consumes the bad token but
    // leaves no stream state behind — the stream reports ok and is
    // reusable. (Only extraction sets the recoverable format state.)
    expect(status(in).ok(), "a read function leaves no format state");
}

void extraction_format_state_recovers_via_clear_input() {
    reset();
    offer_bytes("abc\n");
    int value = 0;
    auto& state = in >> value;
    expect(!ok(status(in)), "the extraction leaves the stream failed");
    expect(clear_input(in).ok(), "clear_input recovers it");
    expect(ok(status(in)), "the stream is clean after clear_input");
}

void read_line_removes_a_carriage_return() {
    reset();
    offer_bytes("ab\r\nc\rd\n");
    auto first = read_line(in);
    expect(first.ok() && std::string_view(basic::detail::data(first.value()),
                                          first.value().length()) == "ab",
           "a \\r before the newline is removed");
    auto second = read_line(in);
    expect(second.ok() && std::string_view(basic::detail::data(second.value()),
                                           second.value().length()) == "c\rd",
           "a \\r elsewhere is content");
}

void a_literal_inserts_its_full_extent() {
    reset();
    stand.initialized = true;
    out << "a\0b";
    static_cast<void>(out.flush());
    const std::string text = accepted();
    expect(text.size() == 3 && text[1] == '\0' && text[2] == 'b',
           "the interior zero and what follows are written");
}

void transport_failure_is_sticky() {
    reset();
    // force the console to fail its read
    stand.forced = mm::stdio::Status::TransportError;
    offer_bytes("x");
    auto result = read_int(in);
    expect(!result.ok(), "a transport failure is a failure");
    expect(result.status().code() == basic::StatusCode::io_error, "the code is io_error");
    // sticky: a second read reports the same failure, not a different one
    auto second = read_int(in);
    expect(!second.ok(), "the failure is sticky");
    expect(second.status().code() == basic::StatusCode::io_error, "the sticky code is io_error");
    // past the failure the stream stays failed until reset
    expect(status(in).ok() == false, "status reports the sticky failure");
}

void an_empty_read_is_a_try_again_failure() {
    reset();
    offer_bytes("x\n");
    auto first = read_line(in);  // consumes "x\n"
    expect(first.ok(), "the line reads");
    auto empty = read_line(in);  // the transport answers Ok with zero bytes
    expect(!empty.ok(), "an empty read is a failure");
    expect(empty.status().code() == basic::StatusCode::timeout,
           "the failure is try-again, not end of input");
    // A try-again is not an end-of-input: the stream is not sticky-failed
    // and a retry is possible.
    expect(ok(status(in)), "an empty read does not stick the stream");
    expect(clear_input(in).ok(), "clear_input does not fail an empty stream");
    // More input later: the stream still reads.
    offer_bytes("y\n");
    auto second = read_line(in);
    expect(second.ok(), "an idle stream reads later");
    expect(std::string_view(basic::detail::data(second.value()), second.value().length()) == "y",
           "the second line is exact");
}

void an_empty_read_recovers_after_more_input() {
    reset();
    offer_bytes("");
    auto result = read_line(in);
    expect(!result.ok(), "empty input is a failure");
    expect(result.status().code() == basic::StatusCode::timeout,
           "the code is timeout, not end of input");
    auto again = read_line(in);
    expect(!again.ok(), "a second read is also a failure");
    expect(again.status().code() == basic::StatusCode::timeout,
           "the code is timeout, not end of input");
    expect(ok(status(in)), "the stream is not sticky-failed");
    // Input arrives later: the stream reads.
    offer_bytes("z\n");
    auto later = read_line(in);
    expect(later.ok(), "a late read succeeds");
    expect(std::string_view(basic::detail::data(later.value()), later.value().length()) == "z",
           "the late line is exact");
}

// in writes are invalid
void in_has_no_output() {
    reset();
    const auto status = in.write("nope");
    expect(!ok(status), "writing to in fails");
    expect(status.code() == basic::StatusCode::invalid_argument,
           "writing to in is invalid_argument");
}

void output_insertion_failure_is_sticky() {
    reset();
    stand.forced = mm::stdio::Status::TransportError;  // the transport fails
    auto& state = out << "first";
    // the stream buffers the write, then the flush surfaces the failure
    static_cast<void>(out.flush());
    expect(status(out).ok() == false, "status reports the sticky output failure");
    expect(out.flush().ok() == false, "later flushes report the same failure");
    expect(status(out).code() == basic::StatusCode::io_error,
           "the sticky code is io_error");
    // tidy up: the transport must not stay dead for the normal-exit hook
    reset();
}

void short_write_is_an_output_failure() {
    reset();
    stand.short_write = true;
    stand.short_write_to = 2;  // the transport takes 2 bytes and answers Ok
    auto& state = out << "hello";
    expect(!out.flush().ok(), "a short write is a failure");
    expect(status(out).code() == basic::StatusCode::io_error,
           "the failure is io_error, not the transport's Ok");
    expect(out.flush().ok() == false, "a later flush reports the same failure");
    reset();
}

void err_short_write_is_an_output_failure() {
    reset();
    stand.short_write = true;
    stand.short_write_to = 1;
    expect(!err.write("oops").ok(), "a short unbuffered write fails");
    expect(status(err).code() == basic::StatusCode::io_error, "the failure is io_error");
    reset();
}

void extraction_recovery_preserves_the_following_line() {
    reset();
    offer_bytes("bad\n42\n");
    int value = 0;
    auto& state = in >> value;  // a malformed token, recoverable
    expect(!ok(status(in)), "the extraction fails");
    expect(clear_input(in).ok(), "clear_input recovers a format error");
    expect(ok(status(in)), "the stream is clean after clear_input");
    auto line = read_line(in);
    expect(line.ok(), "the following line reads");
    expect(std::string_view(basic::detail::data(line.value()), line.value().length()) == "42",
           "clear_input discards only the bad line, not the next one");
}

void read_line_reports_a_device_error_mid_line() {
    reset();
    stand.fill_limit = 2;           // every read takes at most 2 bytes
    stand.fail_on_read_call = 2;    // the second read drops the connection
    offer_bytes("abc");
    auto line = read_line(in);
    expect(!line.ok(), "a device error mid-line fails the read");
    expect(line.status().code() == basic::StatusCode::io_error,
           "the failure is io_error, not a partial success");
    reset();
}

void the_token_completes_across_a_transport_pause() {
    reset();
    offer_bytes("1");
    auto first = read_int(in);
    expect(!first.ok(), "a pause is not a success");
    expect(first.status().code() == basic::StatusCode::timeout,
           "the failure is try-again, not end of input");
    offer_more_bytes("2\n");
    auto second = read_int(in);
    expect(second.ok(), "the token completes once the bytes arrive");
    expect(second.value() == 12, "the token is 12, not a split");
}

void the_extraction_resumes_across_a_transport_pause() {
    reset();
    offer_bytes("1");
    int value = 0;
    auto& state = in >> value;
    expect(ok(status(in)), "a try-again stop does not fail the stream");
    offer_more_bytes("2\n");
    auto& again = in >> value;
    expect(ok(status(in)), "the retry succeeds");
    expect(value == 12, "the extracted value is 12");
}

void recovery_discards_the_rest_of_the_line_across_reads() {
    reset();
    offer_bytes("bad ");
    int value = 0;
    auto& state = in >> value;
    expect(!ok(status(in)), "the extraction fails");
    offer_more_bytes("99\n42\n");
    auto cleared = clear_input(in);
    expect(cleared.ok(), "clear_input succeeds after the rest of the line arrives");
    expect(ok(status(in)), "the stream is clean");
    auto next = read_int(in);
    expect(next.ok(), "the following line reads");
    expect(next.value() == 42, "the failed line was discarded — the next is 42");
}

void the_oversized_token_path_preserves_the_following_line() {
    reset();
    std::string text(1025, 'x');
    text.push_back('\n');
    text.push_back('4');
    text.push_back('2');
    text.push_back('\n');
    offer_bytes(text.c_str());
    int value = 0;
    auto& state = in >> value;
    expect(!ok(status(in)), "the extraction fails");
    auto cleared = clear_input(in);
    expect(cleared.ok(), "clear_input recovers");
    expect(ok(status(in)), "the stream is clean");
    auto next = read_int(in);
    expect(next.ok(), "the following line reads");
    expect(next.value() == 42, "the oversized token was consumed — the next is 42");
}

// ---------------------------------------------------------------------------
// the end of input
// ---------------------------------------------------------------------------

[[nodiscard]] std::string_view as_view(const basic::String& value) {
    return std::string_view(basic::detail::data(value), value.length());
}

// The writer sent a last token and closed: the token is read whole, the
// stream is still good, and only the read after it is the sticky end.
void the_final_token_is_read_before_the_end() {
    reset();
    offer_bytes("41 42");
    stand.ended = true;
    const auto first = read_int(in);
    const auto last = read_int(in);
    expect(first.ok() && first.value() == 41 && last.ok() && last.value() == 42,
           "both tokens are read, the last one ended by the end of input");
    expect(ok(status(in)), "the stream is good after the final token");
    const auto end = read_int(in);
    expect(!end.ok() && end.status().code() == basic::StatusCode::end_of_input,
           "the next read is end_of_input");
    const auto again = read_word(in);
    expect(!again.ok() && again.status().code() == basic::StatusCode::end_of_input &&
               status(in).code() == basic::StatusCode::end_of_input,
           "and the end is sticky");
    expect(clear_input(in).code() == basic::StatusCode::end_of_input,
           "clear_input reports it unchanged");
}

// The extraction form, which the input guard checks: the final token
// validates, and the extraction after it fails with the sticky end.
void the_final_extraction_succeeds_then_ends() {
    reset();
    offer_bytes("7");
    stand.ended = true;
    int value = 0;
    in >> value;
    expect(value == 7 && ok(status(in)), "the final token extracts and the stream is good");
    int next = 3;
    in >> next;
    expect(next == 3 && status(in).code() == basic::StatusCode::end_of_input,
           "the next extraction leaves its target and reports end_of_input");
}

void the_last_line_without_a_newline_is_a_line() {
    reset();
    offer_bytes("first\nlast");
    stand.ended = true;
    const auto first = read_line(in);
    const auto last = read_line(in);
    expect(first.ok() && as_view(first.value()) == "first", "the first line reads");
    expect(last.ok() && as_view(last.value()) == "last", "the unterminated last line is a line");
    const auto end = read_line(in);
    expect(!end.ok() && end.status().code() == basic::StatusCode::end_of_input,
           "with nothing left, read_line is end_of_input");
}

void a_lone_carriage_return_at_the_end_is_content() {
    reset();
    offer_bytes("x\r");
    stand.ended = true;
    const auto line = read_line(in);
    expect(line.ok() && as_view(line.value()) == "x\r",
           "a \\r with no \\n after it, at the end, stays in the line");
}

void an_empty_input_ends_at_once() {
    reset();
    offer_bytes("");
    stand.ended = true;
    const auto result = read_char(in);
    expect(!result.ok() && result.status().code() == basic::StatusCode::end_of_input &&
               status(in).code() == basic::StatusCode::end_of_input,
           "a read with nothing at all is the sticky end straight away");
}

// Fragments: a partial token kept across an idle read, finished by bytes
// and the end arriving later.
void a_partial_token_survives_an_idle_read_and_ends_whole() {
    reset();
    offer_bytes("4");
    const auto idle = read_int(in);
    expect(!idle.ok() && idle.status().code() == basic::StatusCode::timeout && ok(status(in)),
           "an idle read is a try-again that keeps the stream good");
    offer_more_bytes("2");
    stand.ended = true;
    const auto whole = read_int(in);
    expect(whole.ok() && whole.value() == 42, "the token resumes and the end completes it");
    expect(read_int(in).status().code() == basic::StatusCode::end_of_input, "then the end");
}

void recovery_on_the_last_line_completes_at_the_end() {
    reset();
    offer_bytes("x tail");
    stand.ended = true;
    int value = 0;
    in >> value;
    expect(status(in).code() == basic::StatusCode::format, "a bad token sets the format state");
    expect(clear_input(in).ok() && ok(status(in)),
           "clear_input discards the rest of the last line and clears it");
    expect(read_word(in).status().code() == basic::StatusCode::end_of_input,
           "and the next read is the end");
}

// ---------------------------------------------------------------------------
// waiting
// ---------------------------------------------------------------------------

void a_console_that_can_wait_is_waited_for() {
    reset();
    stand.wait = StandConsole::Wait::Deliver;
    stand.later = "123 ";
    const auto result = read_int(in);
    expect(result.ok() && result.value() == 123,
           "an idle read waits once, then reads what arrived");
    expect(stand.wait_calls == 1 && stand.last_wait_ms == 1000,
           "one wait, bounded by stdio_input_wait_ms");
}

void a_wait_that_ends_empty_is_a_try_again() {
    reset();
    offer_bytes("5");
    stand.wait = StandConsole::Wait::Timeout;
    const auto result = read_int(in);
    expect(!result.ok() && result.status().code() == basic::StatusCode::timeout &&
               ok(status(in)),
           "a wait that ends empty is the same try-again");
    stand.wait = StandConsole::Wait::Deliver;
    stand.later = "6";
    stand.end_later = true;
    const auto whole = read_int(in);
    expect(whole.ok() && whole.value() == 56,
           "the partial token survives, and the end during a wait completes it");
}

void a_console_that_cannot_wait_falls_back() {
    reset();
    offer_bytes("");
    const auto result = read_int(in);
    expect(!result.ok() && result.status().code() == basic::StatusCode::timeout &&
               stand.wait_calls == 1,
           "Unsupported from the wait keeps the timeout fallback");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"the final token is read before the end", &the_final_token_is_read_before_the_end},
    {"the final extraction succeeds, then ends", &the_final_extraction_succeeds_then_ends},
    {"the last line without a newline is a line", &the_last_line_without_a_newline_is_a_line},
    {"a lone carriage return at the end is content", &a_lone_carriage_return_at_the_end_is_content},
    {"an empty input ends at once", &an_empty_input_ends_at_once},
    {"a partial token survives an idle read and ends whole",
     &a_partial_token_survives_an_idle_read_and_ends_whole},
    {"recovery on the last line completes at the end", &recovery_on_the_last_line_completes_at_the_end},
    {"a console that can wait is waited for", &a_console_that_can_wait_is_waited_for},
    {"a wait that ends empty is a try-again", &a_wait_that_ends_empty_is_a_try_again},
    {"a console that cannot wait falls back", &a_console_that_cannot_wait_falls_back},
    {"every is_space character separates tokens", &every_is_space_character_separates_tokens},
    {"read_line removes a carriage return before the newline", &read_line_removes_a_carriage_return},
    {"a literal inserts its full extent", &a_literal_inserts_its_full_extent},
    {"out buffers until flush", &out_buffers_until_flush},
    {"out flushes when full", &out_auto_flushes_when_full},
    {"err writes unbuffered", &err_writes_straight_through},
    {"Endl emits a newline and flushes", &endl_emits_newline_and_flushes},
    {"insertion formats values", &insertion_formats_values_here},
    {"insertion of a failed result writes its code name", &insertion_of_failed_result_writes_description},
    {"read_line reads up to newline", &read_line_reads_up_to_newline},
    {"a partial last line resumes across a pause", &read_line_resumes_across_a_transport_pause},
    {"an overlong line reports capacity", &read_line_reports_capacity_on_overlong_line},
    {"read_int reads a token", &read_int_reads_a_token},
    {"read_int fails on malformed token", &read_int_fails_on_malformed_token},
    {"read_byte checks range", &read_byte_checks_range},
    {"read_byte accepts 255 and rejects -1", &read_byte_accepts_signed_token_in_range},
    {"read_char reads one byte without whitespace skip", &read_char_reads_one_byte_without_whitespace_skip},
    {"read_word reads a token", &read_word_reads_a_token},
    {"extraction leaves the stream failed until cleared", &extraction_leaves_stream_failed_until_cleared},
    {"extraction of a string consumes the token", &extraction_of_string_consumes_token},
    {"a read function leaves no format state", &format_failure_is_recoverable_via_clear_input},
    {"extraction recovers via clear_input", &extraction_format_state_recovers_via_clear_input},
    {"transport failure is sticky", &transport_failure_is_sticky},
    {"an empty read is a try-again failure", &an_empty_read_is_a_try_again_failure},
    {"an empty read recovers after more input", &an_empty_read_recovers_after_more_input},
    {"in has no output", &in_has_no_output},
    {"insertion failure is sticky", &output_insertion_failure_is_sticky},
    {"a short write is an output failure", &short_write_is_an_output_failure},
    {"a short unbuffered write is an output failure", &err_short_write_is_an_output_failure},
    {"extraction recovery preserves the following line", &extraction_recovery_preserves_the_following_line},
    {"a device error mid-line fails read_line", &read_line_reports_a_device_error_mid_line},
    {"the token completes across a transport pause", &the_token_completes_across_a_transport_pause},
    {"the extraction resumes the partial token after a pause", &the_extraction_resumes_across_a_transport_pause},
    {"recovery discards the rest of the line across reads", &recovery_discards_the_rest_of_the_line_across_reads},
    {"the oversized token preserves the following line", &the_oversized_token_path_preserves_the_following_line},
};

const mm::test::registrar reg{"basic.stdio", cases};

}  // namespace
