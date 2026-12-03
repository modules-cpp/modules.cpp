// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <source_location>

export module basic.math;

import basic;
import basic.runtime;
import basic.config;
import basic.stdio;

// The `basic.math` module — Level 2 floating point (spec 25).
//
// The bodies live in src/math.cpp: this file is the interface.

static_assert(basic::config::level == 2,
              "basic.math is supplied only by a Level 2 target configuration");

export namespace basic::math {

// Spec 25.6: the nearest float to pi.
constexpr float pi = 3.14159265358979323846f;

// Spec 25.3 and 17.4: a result class over float.
class FloatResult {
public:
  constexpr explicit FloatResult(float value) : value_(value), status_() {}
  explicit FloatResult(basic::Status status,
                       std::source_location at = std::source_location::current())
      : value_(0.0f), status_(status) {
    if (status.ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::result_from_ok,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
  }
  constexpr bool ok() const { return status_.ok(); }
  constexpr basic::Status status() const { return status_; }
  float value(std::source_location at = std::source_location::current()) const {
    if (!ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::value_on_failed,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
    return value_;
  }

private:
  float value_;
  basic::Status status_;
};

// Spec 25.3: conversions.
float to_float(int value);
basic::IntResult truncate_to_int(float value);
basic::IntResult round_to_int(float value);
basic::StringResult to_string(float value);
FloatResult parse_float(const basic::String& text);
FloatResult read_float(basic::stdio::Stream& s);
bool is_nan(float value);
bool is_finite(float value);

// Spec 25.5: functions.
float abs(float value);
float floor(float value);
float ceil(float value);
float sqrt(float value);
float pow(float base, float exponent,
          std::source_location at = std::source_location::current());
float sin(float value);
float cos(float value);
float tan(float value);
float atan2(float y, float x);

}  // namespace basic::math

// Spec 25.6 and 25.7: float on the basic.stdio streams.
export namespace basic::stdio {
Stream& operator<<(Stream& s, float value);
Stream& operator<<(Stream& s, const basic::math::FloatResult& result);
Stream& operator>>(Stream& s, float& value);
}  // namespace basic::stdio
