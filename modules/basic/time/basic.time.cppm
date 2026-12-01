// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>

export module basic.time;

// The `basic.time` module — millisecond timing over std::chrono::steady_clock.
//
// The bodies live in src/time.cpp: this file is the interface, the implementation
// is the implementation. This module is a leaf: it imports nothing, and it does
// not delegate to mm.sketch by default (an MCU target opts in per-target manifest
// entry, never the default).

export namespace basic::time {

// Bounds pinned from the host profile. Delay is clamped to time_max_delay_ms;
// a Timer wait is clamped to time_max_wait_ms. Bounds are not errors: a
// request past the bound waits for the bound, not for the request.
constexpr int time_max_delay_ms = 1000;
constexpr int time_max_wait_ms = 1000;

// Milliseconds since the steady_clock epoch. Monotonic, non-resettable.
long long now_ms();

// Sleep for the clamped amount: negative requests become zero, requests past
// time_max_delay_ms become time_max_delay_ms.
void delay_ms(int ms);

// A single-shot timer: start() marks the origin, elapsed_ms() reports what has
// passed, remaining_ms(target) reports how much is left until the target, and
// wait_ms(ms) blocks for the clamped amount.
class Timer {
public:
  Timer() = default;
  void start();
  long long elapsed_ms() const;
  long long remaining_ms(int target_ms) const;
  void wait_ms(int ms);

private:
  std::chrono::steady_clock::time_point origin_{};
};

}  // namespace basic::time
