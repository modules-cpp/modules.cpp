// basic.stdio over platform.linux.stdio on a real pipe.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <chrono>
#include <string_view>
#include <thread>
#include <unistd.h>

import mm.stdio;
import mm.test;
import basic;
import basic.stdio;
import platform.linux.stdio;

namespace {

using mm::test::expect;
using namespace basic::stdio;

// Puts a pipe's read end on standard input for one case and restores the
// runner's own afterwards; the stream starts fresh each time.
class PipedInput {
public:
    PipedInput() : saved_(::dup(STDIN_FILENO)) {
        expect(::pipe(ends_) == 0, "a pipe opens");
        ::dup2(ends_[0], STDIN_FILENO);
        in = Stream(StreamKind::in);
    }
    ~PipedInput() {
        if (ends_[1] >= 0) ::close(ends_[1]);
        ::close(ends_[0]);
        if (saved_ >= 0) { ::dup2(saved_, STDIN_FILENO); ::close(saved_); }
        in = Stream(StreamKind::in);
    }
    PipedInput(const PipedInput&) = delete;
    PipedInput& operator=(const PipedInput&) = delete;
    PipedInput(PipedInput&&) = delete;
    PipedInput& operator=(PipedInput&&) = delete;

    void send(std::string_view text) const {
        expect(::write(ends_[1], text.data(), text.size()) ==
                   static_cast<ssize_t>(text.size()),
               "the writer sends");
    }
    void close_writer() {
        ::close(ends_[1]);
        ends_[1] = -1;
    }
    [[nodiscard]] int writer() const { return ends_[1]; }

private:
    int saved_;
    int ends_[2]{-1, -1};
};

void a_final_token_then_close_is_read_then_ends() {
    PipedInput input;
    input.send("17 25");
    input.close_writer();    // before the reader has polled at all
    const auto first = read_int(in);
    const auto last = read_int(in);
    expect(first.ok() && first.value() == 17, "the first token reads");
    expect(last.ok() && last.value() == 25 && status(in).ok(),
           "the final token reads whole and the stream is good");
    const auto end = read_int(in);
    expect(!end.ok() && end.status().code() == basic::StatusCode::end_of_input,
           "then end_of_input");
    expect(read_line(in).status().code() == basic::StatusCode::end_of_input &&
               status(in).code() == basic::StatusCode::end_of_input,
           "and it is sticky");
}

void the_final_extraction_succeeds_then_ends() {
    PipedInput input;
    input.send("9");
    input.close_writer();
    int value = 0;
    in >> value;
    expect(value == 9 && status(in).ok(), "the final token extracts and validates");
    in >> value;
    expect(value == 9 && status(in).code() == basic::StatusCode::end_of_input,
           "the next extraction reports the end and keeps the target");
}

// Fragments with pauses shorter than the stream's wait: the console's
// wait_readable carries the read across them, so the token arrives whole
// with no timeout in between, and the close after it ends the input.
void fragments_across_pauses_arrive_whole() {
    PipedInput input;
    const int writer = input.writer();
    std::thread sender([writer] {
        for (const std::string_view part : {"12", "34", " 5", "6\n"}) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            static_cast<void>(::write(writer, part.data(), part.size()));
        }
    });
    const auto first = read_int(in);
    const auto second = read_int(in);
    sender.join();
    input.close_writer();
    expect(first.ok() && first.value() == 1234, "the first token spans two fragments");
    expect(second.ok() && second.value() == 56, "the second spans two more");
    expect(read_int(in).status().code() == basic::StatusCode::end_of_input,
           "the close is the end");
}

void an_idle_writer_is_a_try_again() {
    PipedInput input;
    input.send("8");
    const auto start = std::chrono::steady_clock::now();
    const auto idle = read_int(in);
    const auto took = std::chrono::steady_clock::now() - start;
    expect(!idle.ok() && idle.status().code() == basic::StatusCode::timeout && status(in).ok(),
           "a writer that pauses past the wait is a try-again, not the end");
    expect(took >= std::chrono::milliseconds(900) && took < std::chrono::seconds(3),
           "after one bounded wait");
    input.send("0");
    input.close_writer();
    const auto whole = read_int(in);
    expect(whole.ok() && whole.value() == 80, "the partial token resumes and the end ends it");
}

const mm::test::case_ cases[] = {
    {"a final token then close is read, then ends", &a_final_token_then_close_is_read_then_ends},
    {"the final extraction succeeds, then ends", &the_final_extraction_succeeds_then_ends},
    {"fragments across pauses arrive whole", &fragments_across_pauses_arrive_whole},
    {"an idle writer is a try-again", &an_idle_writer_is_a_try_again},
};

const mm::test::registrar reg{"basic.stdio over platform.linux.stdio", cases};

}  // namespace
