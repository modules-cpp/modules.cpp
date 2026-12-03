// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>

export module basic.runtime;

import basic.config;

// The runtime (spec 15, 16).
//
// This module is the bottom of the program-facing stack: it imports only the
// target configuration, so
// `basic` can both reach a check and terminate through it without any
// dependency that can fail.
//
// Spec 15 requires every `int` arithmetic operation to be checked **before** it
// is performed.  The checks are ordinary inline code, not a sanitizer.

export namespace basic::runtime {

// The four checked runtime errors of spec 15, and the checks that report them.
enum class Check_Kind : int {
  add,                   // int addition overflowed
  sub,                   // int subtraction overflowed
  mul,                   // int multiplication overflowed
  div,                   // division by zero, or INT_MIN / -1
  mod,                   // remainder by zero, or INT_MIN % -1
  neg,                   // negation of INT_MIN
  exit_code_range,       // spec 17.6: an argument outside 0 to 255
  value_on_failed,       // spec 15: value() reached on a failed result
  failure_ok,            // spec 17.3: basic::failure(StatusCode::ok)
  result_from_ok,        // spec 17.4: a result constructed from an ok status
  pow_zero_negative,     // spec 25.5: pow with a zero base and a negative exponent
};

// The target's two statuses (spec 17.1), from the target configuration.
constexpr int runtime_error_status = basic::config::runtime_error_status;
constexpr int output_error_status = basic::config::output_error_status;

// Spec 16 gives a target exactly two termination modes; the configuration
// selects one.
constexpr int termination_mode_reporting = basic::config::termination_reporting;
constexpr int termination_mode_trap = basic::config::termination_trap;
constexpr int termination_mode = basic::config::termination_mode;

// The bound of `int` the checks name explicitly.  Written as an expression, so
// no compiler gets to decide whether `-2147483648` is a literal of a signed
// type that cannot hold it.
constexpr int int_min_value = (-2147483647 - 1);
constexpr int int_max_value = 2147483647;

// Reporting mode (spec 16): flush `out` and `err` ignoring failure, write the
// diagnostic, `std::_Exit(runtime_error_status)`.  The streams belong to
// `basic.stdio`, which imports this module, so the flusher is registered by
// `basic.stdio` when it initialises.  Trap mode has no diagnostic and no
// in-process exit at all, so an unregistered flusher is the trap-mode shape.
using Flush = void (*)();
void register_flush(Flush flush);

// The unbuffered low-level write spec 16.1 requires: `write(2)` on the standard
// error device, from a fixed buffer, with no allocation.
void write_stderr(const char* data, int length);

// `fail` is the whole termination path of reporting mode.  The location is the
// caller's, taken with `std::source_location` at the call site.
[[noreturn]] void fail(Check_Kind kind, const char* file, int line, int column);
[[noreturn]] void fail(const char* what, const char* file, int line, int column);

// The checked operations.  Each checks before performing.
inline int checked_add(int a, int b, const char* file, int line, int column) {
  int result = 0;
  if (__builtin_add_overflow(a, b, &result)) {
    fail(Check_Kind::add, file, line, column);
  }
  return result;
}

inline int checked_sub(int a, int b, const char* file, int line, int column) {
  int result = 0;
  if (__builtin_sub_overflow(a, b, &result)) {
    fail(Check_Kind::sub, file, line, column);
  }
  return result;
}

inline int checked_mul(int a, int b, const char* file, int line, int column) {
  int result = 0;
  if (__builtin_mul_overflow(a, b, &result)) {
    fail(Check_Kind::mul, file, line, column);
  }
  return result;
}

inline int checked_div(int a, int b, const char* file, int line, int column) {
  if (b == 0) {
    fail("division by zero", file, line, column);
  }
  if (a == int_min_value && b == -1) {
    fail("int division overflow: INT_MIN / -1", file, line, column);
  }
  return a / b;
}

inline int checked_mod(int a, int b, const char* file, int line, int column) {
  if (b == 0) {
    fail("remainder by zero", file, line, column);
  }
  if (a == int_min_value && b == -1) {
    fail("int remainder overflow: INT_MIN % -1", file, line, column);
  }
  return a % b;
}

inline int checked_neg(int a, const char* file, int line, int column) {
  if (a == int_min_value) {
    fail("int negation overflow: -INT_MIN", file, line, column);
  }
  return -a;
}

// Spec 19.4: division by zero is a checked runtime error for `float` too.
inline float checked_fdiv(float a, float b, const char* file, int line, int column) {
  if (b == 0.0f) {
    fail("float division by zero", file, line, column);
  }
  return a / b;
}

}  // namespace basic::runtime
