// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>
#include <source_location>
#include <thread>

module basic.time;

// The bodies live here.  Timing is std::chrono::steady_clock, never a
// resettable clock and never an unbounded wait.

namespace basic::time {

namespace {

// The program's start on the monotonic clock: captured during static
// initialization, before main runs.
const std::chrono::steady_clock::time_point program_start =
    std::chrono::steady_clock::now();

}  // namespace

int now_ms(std::source_location at) {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - program_start);
    if (elapsed.count() > static_cast<std::int64_t>(basic::int_max)) {
        basic::runtime::fail("basic::time::now_ms past basic::int_max", at.file_name(),
                             static_cast<int>(at.line()), static_cast<int>(at.column()));
    }
    return static_cast<int>(elapsed.count());
}

basic::Status delay_ms(int ms) {
    if (ms < 0 || ms > max_delay_ms) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (ms == 0) {
        return basic::success();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return basic::success();
}

bool Timer::is_running() const {
    if (!started_) return false;
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - origin_);
    return elapsed.count() < duration_;
}

int Timer::elapsed_ms() const {
    if (!started_) return 0;
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - origin_);
    // Saturate in the clock's own width before narrowing, so an elapsed time
    // past basic::int_max cannot wrap negative (spec 23.3).
    if (elapsed.count() >= static_cast<std::int64_t>(duration_)) {
        return duration_;
    }
    return static_cast<int>(elapsed.count());
}

int Timer::remaining_ms() const {
    if (!is_running()) return 0;
    const int left = duration_ - elapsed_ms();
    return left > 0 ? left : 0;
}

basic::Status Timer::wait_ms(int ms) {
    if (ms < 0 || ms > max_wait_ms) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    // Spec 23.3: a timer never started is invalid_argument; one that has
    // completed since its last start (a zero-duration start included) is ok
    // at once, so a valid wait never races the expiry.
    if (!started_) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (!is_running()) {
        return basic::success();
    }
    const int remaining = remaining_ms();
    const int wait = ms < remaining ? ms : remaining;
    if (wait > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(wait));
    }
    // After the wait, the timer is completed iff it no longer has time left.
    return remaining_ms() == 0 ? basic::success()
                               : basic::Status(basic::StatusCode::timeout);
}

basic::Status start(Timer& t, int duration) {
    if (duration < 0 || duration > max_delay_ms) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (t.started_ && t.is_running()) {
        return basic::Status(basic::StatusCode::busy);
    }
    t.origin_ = std::chrono::steady_clock::now();
    t.duration_ = duration;
    t.started_ = true;
    return basic::success();
}

}  // namespace basic::time
