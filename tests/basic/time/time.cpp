// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
import mm.test;
import basic;
import basic.time;

namespace {

using mm::test::expect;
using namespace basic::time;

void constants_are_pinned() {
    expect(max_delay_ms == 1000, "max delay is 1000 ms");
    expect(max_wait_ms == 1000, "max wait is 1000 ms");
    static_assert(max_delay_ms == 1000);
    static_assert(max_wait_ms == 1000);
}

void now_ms_is_monotone() {
    const int a = now_ms();
    const int b = now_ms();
    expect(b >= a, "now_ms is non-decreasing");
}

void delay_ms_sleeps_and_is_bounded() {
    const int before = now_ms();
    expect(delay_ms(30).ok(), "a legal delay succeeds");
    const int after = now_ms();
    expect(after - before >= 20, "a 30 ms delay actually sleeps");
    expect(after - before < 500, "a 30 ms delay does not over-sleep");
}

void delay_ms_refuses_out_of_range() {
    expect(!delay_ms(1001).ok(), "an over-limit delay is refused");
    expect(delay_ms(1001).code() == basic::StatusCode::invalid_argument,
           "the refusal is invalid_argument");
    expect(!delay_ms(-1).ok(), "a negative delay is refused");
    expect(delay_ms(-1).code() == basic::StatusCode::invalid_argument,
           "the negative refusal is invalid_argument");
}

void start_fills_timer_and_reports_running() {
    Timer timer;
    expect(start(timer, 100).ok(), "a legal start succeeds");
    expect(timer.is_running(), "the timer is running after start");
    expect(timer.elapsed_ms() >= 0, "elapsed is non-negative");
}

void start_refuses_out_of_range() {
    Timer timer;
    expect(!start(timer, 1001).ok(), "an over-limit duration is refused");
    expect(start(timer, 1001).code() == basic::StatusCode::invalid_argument,
           "the refusal is invalid_argument");
    expect(!start(timer, -1).ok(), "a negative duration is refused");
    expect(timer.is_running() == false, "a refused start leaves the timer not running");
}

void start_reports_busy_on_a_running_timer() {
    Timer timer;
    expect(start(timer, 100).ok(), "a legal start succeeds");
    expect(!start(timer, 100).ok(), "a second start while running is refused");
    expect(start(timer, 100).code() == basic::StatusCode::busy,
           "the refusal is busy");
}

void elapsed_saturates_at_the_duration() {
    Timer timer;
    expect(start(timer, 30).ok(), "start succeeds");
    expect(timer.is_running(), "the timer is running");
    while (timer.is_running()) {
        // wait for completion with no limit
    }
    expect(timer.elapsed_ms() == 30, "elapsed saturates at the duration");
    expect(timer.remaining_ms() == 0, "remaining is zero after completion");
    expect(timer.is_running() == false, "the timer is not running after completion");
}

void wait_ms_reports_timeout_when_the_wait_ends_first() {
    Timer timer;
    expect(start(timer, 100).ok(), "start succeeds");
    // 20 ms wait against a 100 ms timer: the wait ends first.
    auto result = timer.wait_ms(20);
    expect(!result.ok(), "a wait that ends first is not ok");
    expect(result.code() == basic::StatusCode::timeout, "the failure is timeout");
}

void wait_ms_reports_ok_when_the_timer_completes() {
    Timer timer;
    expect(start(timer, 40).ok(), "start succeeds");
    auto result = timer.wait_ms(90);
    expect(result.ok(), "a wait that outlives the timer is ok");
}

void wait_ms_on_a_zero_duration_timer_reports_ok() {
    Timer timer;
    expect(start(timer, 0).ok(), "a zero-duration start succeeds");
    // A zero-duration timer has completed since its start: a valid wait
    // reports ok at once (spec 23.3).
    expect(timer.is_running() == false, "a zero-duration timer is not running");
    expect(timer.wait_ms(0).ok(), "wait_ms on a completed timer is ok");
    expect(timer.wait_ms(10).ok(), "a non-zero limit is still ok");
    expect(timer.wait_ms(-1).code() == basic::StatusCode::invalid_argument,
           "an invalid limit takes precedence over the completed timer");
}

void wait_ms_reports_invalid_argument_when_never_started() {
    Timer timer;
    auto result = timer.wait_ms(10);
    expect(!result.ok(), "a wait on a never-started timer is a failure");
    expect(result.code() == basic::StatusCode::invalid_argument,
           "the failure is invalid_argument");
}

void wait_ms_reports_invalid_argument_on_bad_limit() {
    Timer timer;
    expect(start(timer, 100).ok(), "start succeeds");
    expect(!timer.wait_ms(-1).ok(), "a negative wait is refused");
    expect(timer.wait_ms(-1).code() == basic::StatusCode::invalid_argument,
           "the negative refusal is invalid_argument");
    expect(!timer.wait_ms(1001).ok(), "an over-limit wait is refused");
    expect(timer.wait_ms(1001).code() == basic::StatusCode::invalid_argument,
           "the over-limit refusal is invalid_argument");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"now_ms is non-decreasing", &now_ms_is_monotone},
    {"delay_ms sleeps and is bounded", &delay_ms_sleeps_and_is_bounded},
    {"delay_ms refuses out of range", &delay_ms_refuses_out_of_range},
    {"start fills the timer and reports running", &start_fills_timer_and_reports_running},
    {"start refuses out of range", &start_refuses_out_of_range},
    {"start reports busy on a running timer", &start_reports_busy_on_a_running_timer},
    {"elapsed saturates at the duration", &elapsed_saturates_at_the_duration},
    {"wait_ms reports timeout when the wait ends first", &wait_ms_reports_timeout_when_the_wait_ends_first},
    {"wait_ms reports ok when the timer completes", &wait_ms_reports_ok_when_the_timer_completes},
    {"wait_ms on a zero-duration timer is ok", &wait_ms_on_a_zero_duration_timer_reports_ok},
    {"wait_ms on a never-started timer is invalid_argument", &wait_ms_reports_invalid_argument_when_never_started},
    {"wait_ms refuses a bad limit", &wait_ms_reports_invalid_argument_on_bad_limit},
};

const mm::test::registrar reg{"basic.time", cases};

}  // namespace
