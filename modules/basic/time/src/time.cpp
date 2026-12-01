// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>
#include <thread>

module basic.time;

// The bodies live here. Delay is clamped, never failed: the leaf module has no
// runtime error path of its own, and a bound is not an error.

namespace basic::time {

long long now_ms() {
  const auto now = std::chrono::steady_clock::now();
  const auto since_epoch = std::chrono::duration_cast<std::chrono::milliseconds>(
      now.time_since_epoch());
  return since_epoch.count();
}

void delay_ms(int ms) {
  if (ms <= 0) {
    return;
  }
  if (ms > time_max_delay_ms) {
    ms = time_max_delay_ms;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void Timer::start() {
  origin_ = std::chrono::steady_clock::now();
}

long long Timer::elapsed_ms() const {
  const auto now = std::chrono::steady_clock::now();
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      now - origin_);
  return elapsed.count();
}

long long Timer::remaining_ms(int target_ms) const {
  const long long elapsed = elapsed_ms();
  if (elapsed >= target_ms) {
    return 0;
  }
  return static_cast<long long>(target_ms) - elapsed;
}

void Timer::wait_ms(int ms) {
  if (ms <= 0) {
    return;
  }
  if (ms > time_max_wait_ms) {
    ms = time_max_wait_ms;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

}  // namespace basic::time
