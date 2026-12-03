// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

export module basic;

import basic.runtime;
import basic.config;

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

// Spec 17.2: capacity in code units, from the target configuration.
constexpr int string_capacity = basic::config::string_capacity;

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

// Spec 17.3: `basic::success()` reports success, and `basic::failure(code)`
// reports `code`.  `failure(StatusCode::ok)` is a checked runtime error.
constexpr Status success() { return Status{}; }
Status failure(StatusCode code,
               std::source_location at = std::source_location::current());

class String;

// Library-internal helpers shared by the basic modules.  They are not part of
// the profile-facing interface (spec 17.2, 18.2); a program cannot name them.
namespace detail {
// The enumerator name of a status code, as stream insertion writes it.
const char* code_name(StatusCode code);
// The stored code units of a String, for the stream and file implementations.
const char* data(const String& text);
}  // namespace detail

// Spec 17.4's result classes are declared before `String`.
class IntResult;
class ByteResult;
class CharResult;
class StringResult;

// Spec 17.2: a non-template value class of bounded length: a byte string, no
// allocation.
class String {
public:
  String() = default;

  // Spec 6.3: a literal keeps its full extent, interior zeros included, and
  // must fit string_capacity.  N counts the terminator.  This is the one
  // template in the basic modules: no non-template parameter keeps a
  // literal's extent and still converts from a literal implicitly.  It is
  // recorded in docs/modules-c++20.mdy, "Known non-conformance".  Assigning
  // a literal converts it through this constructor and copies.
  template <std::size_t N>
  String(const char (&text)[N]) {
    static_assert(N >= 1, "a string literal has a terminator");
    static_assert(N - 1 <= static_cast<std::size_t>(string_capacity),
                  "string literal exceeds basic::string_capacity");
    assign(text, static_cast<int>(N - 1));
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

private:
  friend const char* detail::data(const String& text);
  void assign(const char* text, int length);

  char data_[string_capacity];
  int length_ = 0;
};

// Spec 17.4: four separate, non-template value classes, each with `ok()`,
// `status()`, and `value()`.
class IntResult {
public:
  // Spec 17.4: R{T} succeeds with the value; R{Status} fails with a
  // status that must not be ok (a checked runtime error otherwise).
  constexpr explicit IntResult(int value) : value_(value), status_() {}
  explicit IntResult(Status status,
                 std::source_location at = std::source_location::current())
      : value_(0), status_(status) {
    if (status.ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::result_from_ok,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
  }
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
  // Library-internal shorthands over the two spec constructors; failed(ok)
  // is the same checked runtime error as R{ok status}.
  static IntResult with(int value) { return IntResult{value}; }
  static IntResult failed(StatusCode code,
                          std::source_location at = std::source_location::current()) {
    return IntResult{Status(code), at};
  }

private:
  int value_ = 0;
  Status status_;
};

class ByteResult {
public:
  // Spec 17.4: R{T} succeeds with the value; R{Status} fails with a
  // status that must not be ok (a checked runtime error otherwise).
  constexpr explicit ByteResult(byte value) : value_(value), status_() {}
  explicit ByteResult(Status status,
                 std::source_location at = std::source_location::current())
      : value_(0), status_(status) {
    if (status.ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::result_from_ok,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
  }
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
  static ByteResult with(byte value) { return ByteResult{value}; }
  static ByteResult failed(StatusCode code,
                           std::source_location at = std::source_location::current()) {
    return ByteResult{Status(code), at};
  }

private:
  byte value_ = 0;
  Status status_;
};

class CharResult {
public:
  // Spec 17.4: R{T} succeeds with the value; R{Status} fails with a
  // status that must not be ok (a checked runtime error otherwise).
  constexpr explicit CharResult(char value) : value_(value), status_() {}
  explicit CharResult(Status status,
                 std::source_location at = std::source_location::current())
      : value_('\0'), status_(status) {
    if (status.ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::result_from_ok,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
  }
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
  static CharResult with(char value) { return CharResult{value}; }
  static CharResult failed(StatusCode code,
                           std::source_location at = std::source_location::current()) {
    return CharResult{Status(code), at};
  }

private:
  char value_ = '\0';
  Status status_;
};

class StringResult {
public:
  // Spec 17.4: R{T} succeeds with the value; R{Status} fails with a status
  // that must not be ok (a checked runtime error otherwise).
  explicit StringResult(const String& value) : value_(value), status_() {}
  explicit StringResult(Status status,
                        std::source_location at = std::source_location::current())
      : value_(), status_(status) {
    if (status.ok()) {
      basic::runtime::fail(basic::runtime::Check_Kind::result_from_ok,
                           at.file_name(), static_cast<int>(at.line()),
                           static_cast<int>(at.column()));
    }
  }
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
  static StringResult with(const String& value) { return StringResult{value}; }
  static StringResult failed(StatusCode code,
                             std::source_location at = std::source_location::current()) {
    return StringResult{Status(code), at};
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
