// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>

export module basic.time;

import basic;

// The `basic.time` module — millisecond timing over std::chrono::steady_clock.
//
// The bodies live in src/time.cpp: this file is the interface, the
// implementation is the implementation. This module imports nothing.
//
// Spec 26: a delay waits up to a limit and is refused past it; a Timer is
// filled only by the free `start` function; `wait_ms` reports timeout/ok/busy.

export namespace basic::time {

// Bounds pinned from the host target configuration.  A delay, start duration,
// or wait longer than the matching limit returns invalid_argument — no
// unbounded wait.
constexpr int max_delay_ms = 1000;
constexpr int max_wait_ms = 1000;

// Current time in milliseconds (spec 26.1).
int now_ms();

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

    // Wait for the timer or until the limit.  Returns timeout when the limit
    // is smaller than the remaining time, ok when the timer is completed by
    // the wait, busy when the timer is not running (never started by start(),
    // a zero-duration start, or a completed timer), and the delay argument
    // failure when the limit is invalid.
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
