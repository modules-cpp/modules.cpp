// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

export module basic;

import basic.runtime;

// The `basic` module (spec 17).
//
// The bodies live in `runtime/`-style separation: this file is the interface,
// `src/basic.cpp` is the implementation (R3), so a program sees declarations
// and the module's text is the specification's shape.

export namespace basic {

// Spec 5.3: an alias for an unsigned 8-bit integer type, a numeric value, not
// `std::byte`.
using byte = unsigned char;

// Spec 17.1.
constexpr int int_min = (-2147483647 - 1);
constexpr int int_max = 2147483647;
constexpr int runtime_error_status = basic::runtime::runtime_error_status;
constexpr int output_error_status = basic::runtime::output_error_status;

// Spec 17.2: capacity in code units, fixed by the target profile.
constexpr int string_capacity = 1024;

// Spec 17.3.  The enum is closed: a C++ enum in a module interface cannot gain
// enumerators elsewhere.
enum class StatusCode : int {
  ok,
  range,
  capacity,
  format,
  end_of_input,
  io_error,
  unsupported,
  permission,
  timeout,
  not_found,
  already_exists,
  busy,
  invalid_argument,
};

// The count is written as a literal, not as `sizeof` a table.
constexpr int status_code_count = 13;
static_assert(static_cast<int>(StatusCode::invalid_argument) + 1 == status_code_count,
              "basic::StatusCode has exactly the 13 enumerators spec 17.3 lists");

class Status {
public:
  constexpr Status() : code_(StatusCode::ok) {}
  constexpr explicit Status(StatusCode code) : code_(code) {}

  constexpr bool ok() const { return code_ == StatusCode::ok; }
  constexpr StatusCode code() const { return code_; }

private:
  StatusCode code_;
};

// Spec 17.3: `basic::success()` reports success.
constexpr Status success() { return Status{}; }

// Spec 17.3: inserting a `basic::Status` writes a short English description of
// its code.  The 13 strings are fixed.
const char* description(StatusCode code);

// Spec 17.4's result classes are declared before `String`.
class IntResult;
class ByteResult;
class CharResult;
class StringResult;

// Spec 17.2: a non-template value class of bounded length, UTF-8, no
// allocation.
class String {
public:
  String() = default;

  String(const char* text) { assign(text); }

  String& operator=(const char* text) {
    assign(text);
    return *this;
  }

  int length() const { return length_; }
  int capacity() const { return string_capacity; }
  bool is_empty() const { return length_ == 0; }

  bool equals(const String& other) const;

  // Spec 17.2: a capacity failure leaves the string **unchanged**.
  Status append(const String& text);
  Status append(char c);

  // Spec 17.2: `range` outside 0 to length() - 1.
  CharResult char_at(int index) const;

  const char* data() const { return data_; }

private:
  void assign(const char* text);

  char data_[string_capacity];
  int length_ = 0;
};

// Spec 17.4: four separate, non-template value classes, each with `ok()`,
// `status()`, and `value()`.
class IntResult {
public:
  IntResult() = default;
  constexpr IntResult(int value, Status status) : value_(value), status_(status) {}
  constexpr bool ok() const { return status_.ok(); }
  constexpr Status status() const { return status_; }
  int value(std::source_location at = std::source_location::current()) const {
    if (!ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::value_on_failed,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
    return value_;
  }
  static IntResult with(int value) { return IntResult(value, basic::success()); }
  static IntResult failed(StatusCode code) {
    return IntResult(0, Status(code));
  }

private:
  int value_ = 0;
  Status status_;
};

class ByteResult {
public:
  ByteResult() = default;
  constexpr ByteResult(byte value, Status status) : value_(value), status_(status) {}
  constexpr bool ok() const { return status_.ok(); }
  constexpr Status status() const { return status_; }
  byte value(std::source_location at = std::source_location::current()) const {
    if (!ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::value_on_failed,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
    return value_;
  }
  static ByteResult with(byte value) { return ByteResult(value, basic::success()); }
  static ByteResult failed(StatusCode code) { return ByteResult(0, Status(code)); }

private:
  byte value_ = 0;
  Status status_;
};

class CharResult {
public:
  CharResult() = default;
  constexpr CharResult(char value, Status status) : value_(value), status_(status) {}
  constexpr bool ok() const { return status_.ok(); }
  constexpr Status status() const { return status_; }
  char value(std::source_location at = std::source_location::current()) const {
    if (!ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::value_on_failed,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
    return value_;
  }
  static CharResult with(char value) { return CharResult(value, basic::success()); }
  static CharResult failed(StatusCode code) { return CharResult('\0', Status(code)); }

private:
  char value_ = '\0';
  Status status_;
};

class StringResult {
public:
  StringResult() = default;
  StringResult(const String& value, Status status) : value_(value), status_(status) {}
  bool ok() const { return status_.ok(); }
  Status status() const { return status_; }
  const String& value(std::source_location at = std::source_location::current()) const {
    if (!ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::value_on_failed,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
    return value_;
  }
  static StringResult with(const String& value) {
    return StringResult(value, basic::success());
  }
  static StringResult failed(StatusCode code) {
    return StringResult(String(), Status(code));
  }

private:
  String value_;
  Status status_;
};

// Spec 17.5.
int to_int(byte value);
ByteResult to_byte(int value);
int char_code(char c);
CharResult to_char(int value);
StringResult to_string(int value);
IntResult parse_int(const String& text);

// Spec 17.6: an argument outside 0 to 255 is a checked runtime error (spec 15).
int exit_code(int value,
              std::source_location at = std::source_location::current());

// Spec 17.7: fixed ASCII code values, never the locale.
bool is_digit(char c);
bool is_letter(char c);
bool is_space(char c);

}  // namespace basic
