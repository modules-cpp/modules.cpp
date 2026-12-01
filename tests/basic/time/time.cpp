// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
import mm.test;
import basic.time;

namespace {

using mm::test::expect;
using namespace basic::time;

void constants_are_pinned() {
    expect(time_max_delay_ms == 1000, "max delay is 1000 ms");
    expect(time_max_wait_ms == 1000, "max wait is 1000 ms");
}

static_assert(time_max_delay_ms == 1000);
static_assert(time_max_wait_ms == 1000);

void now_ms_is_monotone() {
    const long long a = now_ms();
    const long long b = now_ms();
    expect(b >= a, "now_ms is non-decreasing");
}

void delay_ms_is_bounded_and_sleeps() {
    const long long before = now_ms();
    delay_ms(50);
    const long long after = now_ms();
    expect(after - before >= 40, "a 50 ms delay actually sleeps");
    expect(after - before < 500, "a 50 ms delay does not over-sleep");
}

void delay_ms_clamps_to_bound() {
    const long long before = now_ms();
    delay_ms(1000000);
    const long long after = now_ms();
    const long long elapsed = after - before;
    expect(elapsed >= 900, "an over-bound delay waits for the bound");
    expect(elapsed < 2000, "an over-bound delay clamps to the bound");
}

void timer_measures_elapsed_and_remaining() {
    Timer timer;
    timer.start();
    const long long elapsed_before = timer.elapsed_ms();
    delay_ms(30);
    const long long elapsed_after = timer.elapsed_ms();
    expect(elapsed_after >= elapsed_before, "elapsed is non-decreasing");
    expect(elapsed_after >= 20, "elapsed grows past a sleep");
    expect(timer.remaining_ms(elapsed_after + 1) >= 0, "remaining is never negative");
    expect(timer.remaining_ms(elapsed_after - 1) == 0, "past-target remaining is zero");
}

void timer_wait_clamps_to_bound() {
    Timer timer;
    timer.start();
    const long long before = now_ms();
    timer.wait_ms(1000000);
    const long long after = now_ms();
    const long long elapsed = after - before;
    expect(elapsed >= 900, "an over-bound wait waits for the bound");
    expect(elapsed < 2000, "an over-bound wait clamps to the bound");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"now_ms is non-decreasing", &now_ms_is_monotone},
    {"delay_ms sleeps and stays bounded", &delay_ms_is_bounded_and_sleeps},
    {"delay_ms clamps to the bound", &delay_ms_clamps_to_bound},
    {"Timer measures elapsed and remaining", &timer_measures_elapsed_and_remaining},
    {"Timer wait clamps to the bound", &timer_wait_clamps_to_bound},
};

const mm::test::registrar reg{"basic.time", cases};

}  // namespace
