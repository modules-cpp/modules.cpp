// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <unistd.h>

module basic.runtime;

// The termination path (spec 16, reporting mode).
//
// Spec 16.1 is precise about the diagnostic, and the shape is load-bearing:
// formatted into a **fixed** buffer, written with `write(2)` on the standard
// error device, never through `basic::stdio::err`, never allocating.
//
// Spec 16.2 follows from the last line of this file: `std::_Exit` runs no
// static destructors, so the exit-time output check of spec 18.4 does not run
// after a runtime error and cannot replace `runtime_error_status`.

namespace basic::runtime {
namespace {

Flush flusher = nullptr;

const char* name_of(Check_Kind kind) {
  switch (kind) {
    case Check_Kind::add: return "int addition overflow";
    case Check_Kind::sub: return "int subtraction overflow";
    case Check_Kind::mul: return "int multiplication overflow";
    case Check_Kind::div: return "int division";
    case Check_Kind::mod: return "int remainder";
    case Check_Kind::neg: return "int negation overflow";
    case Check_Kind::exit_code_range:
      return "basic::exit_code argument outside 0 to 255";
    case Check_Kind::value_on_failed:
      return "value() reached on a failed result";
    case Check_Kind::failure_ok:
      return "basic::failure called with StatusCode::ok";
    case Check_Kind::result_from_ok:
      return "a result constructed from an ok status";
    case Check_Kind::pow_zero_negative:
      return "basic::math::pow with a zero base and a negative exponent";
  }
  return "runtime error";
}

// Spec 16.1's fixed buffer.  512 bytes is more than any diagnostic this file
// can produce.
void write_diagnostic(const char* what, const char* file, int line, int column) {
  char buffer[512];
  int length = std::snprintf(buffer, sizeof(buffer),
                             "basic: runtime error: %s at %s:%d:%d\n", what,
                             file, line, column);
  if (length < 0) {
    return;
  }
  if (length > static_cast<int>(sizeof(buffer)) - 1) {
    length = static_cast<int>(sizeof(buffer)) - 1;
  }
  write_stderr(buffer, length);
}

}  // namespace

void register_flush(Flush flush) { flusher = flush; }

void write_stderr(const char* data, int length) {
  const char* at = data;
  int left = length;
  while (left > 0) {
    const long written = ::write(2, at, static_cast<std::size_t>(left));
    if (written <= 0) {
      return;
    }
    at += written;
    left -= static_cast<int>(written);
  }
}

void fail(Check_Kind kind, const char* file, int line, int column) {
  fail(name_of(kind), file, line, column);
}

void fail(const char* what, const char* file, int line, int column) {
  if (termination_mode == termination_mode_trap) {
    __builtin_trap();
    __builtin_unreachable();
  }
  if (flusher != nullptr) {
    flusher();
  }
  write_diagnostic(what, file, line, column);
  std::_Exit(runtime_error_status);
}

}  // namespace basic::runtime
