// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>
#include <source_location>

export module basic.time;

import basic;
import basic.runtime;
import basic.config;

// The `basic.time` module — millisecond timing over std::chrono::steady_clock.
//
// The bodies live in src/time.cpp: this file is the interface, the
// implementation is the implementation.
//
// Spec 26: a delay waits up to a limit and is refused past it; a Timer is
// filled only by the free `start` function; `wait_ms` reports
// timeout/ok/invalid_argument.

export namespace basic::time {

// Bounds pinned from the host target configuration.  A delay, start duration,
// or wait longer than the matching limit returns invalid_argument — no
// unbounded wait.
constexpr int max_delay_ms = basic::config::time_max_delay_ms;
constexpr int max_wait_ms = basic::config::time_max_wait_ms;

// Milliseconds since program start, from a monotonic clock (spec 23.1).
// When the elapsed time would exceed basic::int_max (about 24.86 days),
// reaching the call is a checked runtime error.
int now_ms(std::source_location at = std::source_location::current());

// Wait up to `ms` milliseconds (spec 26.1).  Over-limit or negative
// arguments return invalid_argument.
basic::Status delay_ms(int ms);

// A single-shot timer: fill it with the free `start` function, then read its
// state.  `start` is the only documented way to fill a Timer.
class Timer {
public:
    Timer() = default;
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
    Timer(Timer&&) = delete;
    Timer& operator=(Timer&&) = delete;

    // Elapsed milliseconds, saturated at the started duration.
    int elapsed_ms() const;

    // Remaining milliseconds, or 0 when not running.
    int remaining_ms() const;

    // Running state.
    bool is_running() const;

    // Wait for the timer or until the limit (spec 23.3).  The limit is
    // checked first: a negative limit or one above max_wait_ms returns
    // invalid_argument whatever the timer state.  Then: invalid_argument
    // when the timer has never been started; ok at once when it has
    // completed since its last start (including a zero-duration start); ok
    // when the wait completes it; timeout when the limit is smaller than the
    // remaining time.
    basic::Status wait_ms(int ms);

private:
    friend basic::Status start(Timer& t, int duration);

    std::chrono::steady_clock::time_point origin_{};
    int duration_ = 0;
    bool started_ = false;
};

// Starts the timer for a duration (spec 26.3).  busy when the timer is
// already running; invalid_argument when the duration is negative or exceeds
// max_delay_ms.  The only documented way to fill a Timer.
basic::Status start(Timer& t, int duration);

}  // namespace basic::time
