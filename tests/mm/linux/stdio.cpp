// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <array>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

import mm.test;
import mm.stdio;
import platform.linux.stdio;

namespace {

using mm::test::expect;

void stdio_initialize_sets_sigpipe_to_ignore() {
    static constexpr std::array monitored_signals{
        SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGUSR1, SIGUSR2};

    std::array<struct sigaction, monitored_signals.size()> before{};
    for (std::size_t i = 0; i < monitored_signals.size(); ++i) {
        sigaction(monitored_signals[i], nullptr, &before[i]);
    }

    struct sigaction original_pipe{};
    sigaction(SIGPIPE, nullptr, &original_pipe);

    // Reset SIGPIPE to default to assert that initialize alters it.
    struct sigaction reset_action{};
    reset_action.sa_handler = SIG_DFL;
    sigaction(SIGPIPE, &reset_action, nullptr);

    // This binary links one console provider and no stand-in, so the seam is
    // the Linux one. Ok rules out the unserved fallback, which answers
    // Unsupported to everything; a second registrant would show up here rather
    // than as a puzzling SIGPIPE result below.
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok,
           "Linux console initialization succeeds, so the seam is a real provider");

    struct sigaction current_pipe{};
    sigaction(SIGPIPE, nullptr, &current_pipe);
    expect(current_pipe.sa_handler == SIG_IGN,
           "initialize sets SIGPIPE to SIG_IGN");

    // Assert that no other signal disposition was altered
    for (std::size_t i = 0; i < monitored_signals.size(); ++i) {
        struct sigaction current{};
        sigaction(monitored_signals[i], nullptr, &current);
        expect(current.sa_handler == before[i].sa_handler &&
                   current.sa_flags == before[i].sa_flags,
               "initialize alters no other signal disposition");
    }

    // Restore original SIGPIPE disposition
    sigaction(SIGPIPE, &original_pipe, nullptr);
}

// Swaps a pipe end onto one of the standard descriptors for the duration
// of a check, and puts the original back afterwards, so the console can be
// driven to its failure paths without touching the test runner's own I/O.
class BorrowedDescriptor {
public:
    BorrowedDescriptor(int target, int replacement)
        : target_(target), saved_(::dup(target)) {
        ::dup2(replacement, target);
    }
    ~BorrowedDescriptor() {
        if (saved_ >= 0) { ::dup2(saved_, target_); ::close(saved_); }
    }
    BorrowedDescriptor(const BorrowedDescriptor&) = delete;
    BorrowedDescriptor& operator=(const BorrowedDescriptor&) = delete;
    BorrowedDescriptor(BorrowedDescriptor&&) = delete;
    BorrowedDescriptor& operator=(BorrowedDescriptor&&) = delete;

private:
    int target_;
    int saved_;
};

// Fills a descriptor without blocking, then puts its flags back so the
// console meets a blocking end.
void fill(int fd) {
    const int flags = ::fcntl(fd, F_GETFL);
    expect(flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0,
           "the fill is nonblocking");
    std::array<std::byte, 4096> page{};
    while (::write(fd, page.data(), page.size()) > 0) {}
    expect(::fcntl(fd, F_SETFL, flags) == 0, "the console sees a blocking end");
}

void interrupting_alarm(int) {}

void write_returns_under_a_storm_of_signals() {
    // A signal interrupts poll, and the console must recompute what is left
    // rather than start its wait again: a hundred interruptions a second
    // must not stretch a one-second call.
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::pipe(ends) == 0, "a pipe opens");
    fill(ends[1]);
    struct sigaction storm{};
    storm.sa_handler = &interrupting_alarm;  // no SA_RESTART: poll sees EINTR
    struct sigaction before{};
    expect(::sigaction(SIGALRM, &storm, &before) == 0, "an interrupting handler is set");
    itimerval every_ten_ms{{0, 10'000}, {0, 10'000}};
    itimerval off{{0, 0}, {0, 0}};
    expect(::setitimer(ITIMER_REAL, &every_ten_ms, nullptr) == 0, "the storm starts");
    std::array<std::byte, 4096> page{};
    std::size_t written = 77;
    mm::stdio::Status status;
    const auto start = std::chrono::steady_clock::now();
    {
        BorrowedDescriptor stdout_is_full(STDOUT_FILENO, ends[1]);
        status = console.write(page, written);
    }
    const auto took = std::chrono::steady_clock::now() - start;
    ::setitimer(ITIMER_REAL, &off, nullptr);
    ::sigaction(SIGALRM, &before, nullptr);
    ::close(ends[0]);
    ::close(ends[1]);
    expect(status == mm::stdio::Status::Ok && written == 0,
           "the interrupted write is Ok with nothing written");
    expect(took >= std::chrono::milliseconds(900) && took < std::chrono::seconds(3),
           "the signals did not stretch the deadline");
}

void write_to_a_full_socket_returns() {
    // A socket cannot be reopened through /proc, so the console sends with
    // MSG_DONTWAIT instead; a peer that has stopped reading must not hold it.
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::socketpair(AF_UNIX, SOCK_STREAM, 0, ends) == 0, "a socket pair opens");
    fill(ends[1]);
    std::array<std::byte, 4096> page{};
    std::size_t written = 77;
    mm::stdio::Status status;
    const auto start = std::chrono::steady_clock::now();
    {
        BorrowedDescriptor stdout_is_a_socket(STDOUT_FILENO, ends[1]);
        status = console.write(page, written);
    }
    const auto took = std::chrono::steady_clock::now() - start;
    const int after = ::fcntl(ends[1], F_GETFL);
    ::close(ends[0]);
    ::close(ends[1]);
    expect(status == mm::stdio::Status::Ok && written == 0,
           "a full socket with a live peer is Ok with nothing written");
    expect(took >= std::chrono::milliseconds(900) && took < std::chrono::seconds(3),
           "the socket write returned at its deadline rather than blocking");
    expect(after >= 0 && (after & O_NONBLOCK) == 0,
           "the socket's own flags are left as they were");
}

void write_failure_leaves_written_alone() {
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::pipe(ends) == 0, "a pipe opens");
    ::close(ends[0]);  // no reader: the first write answers EPIPE
    const std::array<std::byte, 4> text{std::byte{'m'}, std::byte{'m'},
                                        std::byte{'\n'}, std::byte{'\n'}};
    std::size_t written = 77;
    mm::stdio::Status status;
    {
        BorrowedDescriptor stdout_is_broken(STDOUT_FILENO, ends[1]);
        status = console.write(text, written);
    }
    ::close(ends[1]);
    expect(status == mm::stdio::Status::TransportError && written == 77,
           "a broken pipe is TransportError and written keeps its sentinel");
    expect(console.write(text, written) == mm::stdio::Status::TransportError &&
               written == 77,
           "lost output stays lost, and still leaves written alone");
}

// A pipe whose writer has closed with nothing sent is an ordinary end of
// input, not a lost transport: EndOfInput, with count left alone, and
// sticky for that input.
void an_empty_closed_pipe_is_the_end() {
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::pipe(ends) == 0, "a pipe opens");
    ::close(ends[1]);
    std::array<std::byte, 8> buffer{};
    std::size_t count = 77;
    mm::stdio::Status first;
    mm::stdio::Status second;
    {
        BorrowedDescriptor stdin_is_closed(STDIN_FILENO, ends[0]);
        first = console.read(buffer, count);
        second = console.read(buffer, count);
    }
    ::close(ends[0]);
    expect(first == mm::stdio::Status::EndOfInput && count == 77,
           "an empty, closed pipe is EndOfInput and count keeps its sentinel");
    expect(second == mm::stdio::Status::EndOfInput, "and the end is sticky");
}

// The regression: the writer sends a final token and closes before the
// reader polls. The hang-up must not discard what is queued: the token is
// read first, and only the read after it is the end.
void a_final_token_is_read_before_the_end() {
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::pipe(ends) == 0, "a pipe opens");
    constexpr std::string_view token = "42 final";
    expect(::write(ends[1], token.data(), token.size()) ==
               static_cast<ssize_t>(token.size()),
           "the writer sends its last token");
    ::close(ends[1]);
    std::array<std::byte, 64> buffer{};
    std::size_t count = 0;
    std::size_t after = 77;
    mm::stdio::Status read;
    mm::stdio::Status end;
    {
        BorrowedDescriptor stdin_has_a_token(STDIN_FILENO, ends[0]);
        read = console.read(buffer, count);
        end = console.read(buffer, after);
    }
    ::close(ends[0]);
    expect(read == mm::stdio::Status::Ok && count == token.size() &&
               std::memcmp(buffer.data(), token.data(), token.size()) == 0,
           "the queued token is read despite the hang-up");
    expect(end == mm::stdio::Status::EndOfInput && after == 77, "then the end");
}

void an_empty_destination_cannot_establish_the_end() {
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::pipe(ends) == 0, "a pipe opens");
    ::close(ends[1]);
    std::array<std::byte, 8> buffer{};
    std::size_t empty_count = 77;
    std::size_t count = 77;
    mm::stdio::Status empty;
    mm::stdio::Status real;
    {
        BorrowedDescriptor stdin_is_closed(STDIN_FILENO, ends[0]);
        empty = console.read(std::span<std::byte>{}, empty_count);
        real = console.read(buffer, count);
    }
    ::close(ends[0]);
    expect(empty == mm::stdio::Status::Ok && empty_count == 0,
           "a read asking for nothing is Ok with nothing");
    expect(real == mm::stdio::Status::EndOfInput,
           "and the end is still there for a real read");
}

// A redirected standard input is a new input: an end recorded for the old
// one does not carry over.
void the_end_belongs_to_one_input() {
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int first[2]{};
    int second[2]{};
    expect(::pipe(first) == 0 && ::pipe(second) == 0, "two pipes open");
    ::close(first[1]);
    expect(::write(second[1], "x", 1) == 1, "the second pipe holds a byte");
    std::array<std::byte, 8> buffer{};
    std::size_t count = 0;
    mm::stdio::Status ended;
    mm::stdio::Status fresh;
    {
        BorrowedDescriptor stdin_is_first(STDIN_FILENO, first[0]);
        ended = console.read(buffer, count);
    }
    {
        BorrowedDescriptor stdin_is_second(STDIN_FILENO, second[0]);
        fresh = console.read(buffer, count);
    }
    ::close(first[0]);
    ::close(second[0]);
    ::close(second[1]);
    expect(ended == mm::stdio::Status::EndOfInput, "the first input ends");
    expect(fresh == mm::stdio::Status::Ok && count == 1, "the second input reads its byte");
}

void waiting_reports_bytes_the_end_or_a_timeout() {
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::pipe(ends) == 0, "a pipe opens");
    mm::stdio::Status idle;
    mm::stdio::Status bytes;
    mm::stdio::Status hung_up;
    std::chrono::steady_clock::duration took{};
    {
        BorrowedDescriptor stdin_is_the_pipe(STDIN_FILENO, ends[0]);
        const auto start = std::chrono::steady_clock::now();
        idle = console.wait_readable(50);
        took = std::chrono::steady_clock::now() - start;
        expect(::write(ends[1], "y", 1) == 1, "a byte arrives");
        bytes = console.wait_readable(1000);
        std::array<std::byte, 8> buffer{};
        std::size_t count = 0;
        expect(console.read(buffer, count) == mm::stdio::Status::Ok && count == 1,
               "and is read");
        ::close(ends[1]);
        hung_up = console.wait_readable(1000);
    }
    ::close(ends[0]);
    expect(idle == mm::stdio::Status::Timeout && took >= std::chrono::milliseconds(45) &&
               took < std::chrono::seconds(2),
           "an idle pipe with a live writer times out at its bound");
    expect(bytes == mm::stdio::Status::Ok, "a waiting byte is readable");
    expect(hung_up == mm::stdio::Status::Ok, "a closed writer is readable: the end is ready");
}

void write_returns_when_the_reader_stops_reading() {
    // A live reader that never reads: the pipe fills, and a blocking write
    // would wait for it forever. The console must give up within its
    // deadline and answer Ok with what it managed, which is nothing. This
    // runs before the broken-pipe check, since that one leaves the console's
    // output recorded as lost for the rest of the process.
    auto& console = mm::stdio::selected_console();
    expect(console.initialize() == mm::stdio::Status::Ok, "console initializes");
    int ends[2]{};
    expect(::pipe(ends) == 0, "a pipe opens");
    fill(ends[1]);
    std::array<std::byte, 4096> page{};
    std::size_t written = 77;
    mm::stdio::Status status;
    const auto start = std::chrono::steady_clock::now();
    {
        BorrowedDescriptor stdout_is_full(STDOUT_FILENO, ends[1]);
        status = console.write(page, written);
    }
    const auto took = std::chrono::steady_clock::now() - start;
    const int after = ::fcntl(ends[1], F_GETFL);
    ::close(ends[0]);
    ::close(ends[1]);
    expect(status == mm::stdio::Status::Ok && written == 0,
           "a full pipe with a live reader is Ok with nothing written");
    expect(after >= 0 && (after & O_NONBLOCK) == 0,
           "the inherited description's flags are left as they were");
    expect(took >= std::chrono::milliseconds(900) && took < std::chrono::seconds(3),
           "the write returned at its deadline rather than blocking");
}

const mm::test::case_ cases[]{
    {"SIGPIPE is SIG_IGN and others unaltered",
     &stdio_initialize_sets_sigpipe_to_ignore},
    {"full pipe does not block", &write_returns_when_the_reader_stops_reading},
    {"signals do not stretch the deadline", &write_returns_under_a_storm_of_signals},
    {"full socket does not block", &write_to_a_full_socket_returns},
    {"write failure preserves written", &write_failure_leaves_written_alone},
    {"an empty closed pipe is the end", &an_empty_closed_pipe_is_the_end},
    {"a final token is read before the end", &a_final_token_is_read_before_the_end},
    {"an empty destination cannot establish the end",
     &an_empty_destination_cannot_establish_the_end},
    {"the end belongs to one input", &the_end_belongs_to_one_input},
    {"waiting reports bytes, the end, or a timeout",
     &waiting_reports_bytes_the_end_or_a_timeout},
};
const mm::test::registrar reg{"platform.linux.stdio", cases};

}
