// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>
#include <thread>

module basic.time;

// The bodies live here.  Timing is std::chrono::steady_clock, never a
// resettable clock and never an unbounded wait.

namespace basic::time {

int now_ms() {
    const auto now = std::chrono::steady_clock::now();
    const auto since_epoch = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch());
    return static_cast<int>(since_epoch.count());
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
    const int clamped = static_cast<int>(elapsed.count());
    return clamped < duration_ ? clamped : duration_;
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
    // Not running — never started by start(), a zero-duration start, or a
    // completed timer — is busy, never ok.  Spec 26.3.
    if (!started_ || !is_running()) {
        return basic::Status(basic::StatusCode::busy);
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
