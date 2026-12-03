// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

module basic;

// The bodies of spec 17.

namespace basic {
namespace {

// The decimal rendering of an `int`, into the caller's buffer.
int render_int(int value, char* out, int capacity) {
  char digits[16];
  int count = 0;
  unsigned int magnitude = 0;
  bool negative = value < 0;
  magnitude = negative ? (0u - static_cast<unsigned int>(value))
                       : static_cast<unsigned int>(value);
  do {
    const unsigned int digit = magnitude % 10u;
    magnitude /= 10u;
    digits[count++] = static_cast<char>('0' + static_cast<int>(digit));
  } while (magnitude != 0u);

  // The text and its terminator must both fit `capacity` bytes.
  const int need = count + (negative ? 1 : 0);
  if (need + 1 > capacity) {
    return -1;
  }
  int at = 0;
  if (negative) {
    out[at++] = '-';
  }
  while (count > 0) {
    out[at++] = digits[--count];
  }
  out[at] = '\0';
  return at;
}

}  // namespace

Status failure(StatusCode code, std::source_location at) {
  if (code == StatusCode::ok) {
    basic::runtime::fail(basic::runtime::Check_Kind::failure_ok, at.file_name(),
                         static_cast<int>(at.line()), static_cast<int>(at.column()));
  }
  return Status(code);
}

namespace detail {

// Spec 18.2: insertion writes the enumerator name of spec 17.3.
const char* code_name(StatusCode code) {
  switch (code) {
    case StatusCode::ok: return "ok";
    case StatusCode::range: return "range";
    case StatusCode::capacity: return "capacity";
    case StatusCode::format: return "format";
    case StatusCode::end_of_input: return "end_of_input";
    case StatusCode::io_error: return "io_error";
    case StatusCode::unsupported: return "unsupported";
    case StatusCode::permission: return "permission";
    case StatusCode::timeout: return "timeout";
    case StatusCode::not_found: return "not_found";
    case StatusCode::already_exists: return "already_exists";
    case StatusCode::busy: return "busy";
    case StatusCode::invalid_argument: return "invalid_argument";
  }
  return "unknown";
}

const char* data(const String& text) { return text.data_; }

}  // namespace detail

// ---------------------------------------------------------------------------
// basic::String (spec 17.2)
// ---------------------------------------------------------------------------

void String::assign(const char* text, int length) {
  // The length is the literal's full extent (spec 6.3), checked against
  // string_capacity where the literal is converted.
  length_ = 0;
  while (length_ < length && length_ < string_capacity) {
    data_[length_] = text[length_];
    ++length_;
  }
}

bool String::equals(const String& other) const {
  if (length_ != other.length_) {
    return false;
  }
  for (int at = 0; at < length_; ++at) {
    if (data_[at] != other.data_[at]) {
      return false;
    }
  }
  return true;
}

Status String::append(const String& text) {
  if (length_ + text.length_ > string_capacity) {
    return Status(StatusCode::capacity);
  }
  for (int at = 0; at < text.length_; ++at) {
    data_[length_ + at] = text.data_[at];
  }
  length_ += text.length_;
  return success();
}

Status String::append(char c) {
  if (length_ + 1 > string_capacity) {
    return Status(StatusCode::capacity);
  }
  data_[length_++] = c;
  return success();
}

CharResult String::char_at(int index) const {
  if (index < 0 || index > length_ - 1) {
    return CharResult::failed(StatusCode::range);
  }
  return CharResult::with(data_[index]);
}

// ---------------------------------------------------------------------------
// Conversions (spec 17.5)
// ---------------------------------------------------------------------------

int to_int(byte value) { return static_cast<int>(value); }

ByteResult to_byte(int value) {
  if (value < 0 || value > 255) {
    return ByteResult::failed(StatusCode::range);
  }
  return ByteResult::with(static_cast<byte>(value));
}

int char_code(char c) {
  return static_cast<int>(static_cast<unsigned char>(c));
}

CharResult to_char(int value) {
  if (value < 0 || value > 255) {
    return CharResult::failed(StatusCode::range);
  }
  return CharResult::with(static_cast<char>(static_cast<unsigned char>(value)));
}

StringResult to_string(int value) {
  String text;
  char buffer[16];
  const int length = render_int(value, buffer, static_cast<int>(sizeof(buffer)));
  if (length < 0 || length > string_capacity) {
    return StringResult::failed(StatusCode::capacity);
  }
  for (int at = 0; at < length; ++at) {
    text.append(buffer[at]);
  }
  return StringResult::with(text);
}

IntResult parse_int(const String& text) {
  const int length = text.length();
  if (length == 0) {
    return IntResult::failed(StatusCode::format);
  }
  const char* data = detail::data(text);
  int at = 0;
  bool negative = false;
  if (data[0] == '+' || data[0] == '-') {
    negative = data[0] == '-';
    at = 1;
    if (at >= length) {
      return IntResult::failed(StatusCode::format);
    }
  }
  const unsigned int limit = negative ? static_cast<unsigned int>(int_max) + 1u
                                       : static_cast<unsigned int>(int_max);
  unsigned int magnitude = 0;
  for (; at < length; ++at) {
    const char c = data[at];
    if (c < '0' || c > '9') {
      return IntResult::failed(StatusCode::format);
    }
    const unsigned int digit = static_cast<unsigned int>(c - '0');
    // Reject before the multiply so an over-long magnitude never wraps.
    // limit is always >= 9 here (negative limit is int_max + 1), so the
    // unsigned subtraction cannot underflow.
    if (magnitude > (limit - digit) / 10u) {
      return IntResult::failed(StatusCode::range);
    }
    magnitude = magnitude * 10u + digit;
  }
  if (negative) {
    // The negative minimum is its own magnitude, never a negation of a
    // wrapped unsigned value.
    if (magnitude == static_cast<unsigned int>(int_max) + 1u) {
      return IntResult::with(int_min);
    }
    return IntResult::with(-static_cast<int>(magnitude));
  }
  return IntResult::with(static_cast<int>(magnitude));
}

// ---------------------------------------------------------------------------
// exit_code (spec 17.6), classifiers (spec 17.7)
// ---------------------------------------------------------------------------

int exit_code(int value, std::source_location at) {
  if (value < 0 || value > 255) {
    basic::runtime::fail(basic::runtime::Check_Kind::exit_code_range,
                         at.file_name(), static_cast<int>(at.line()),
                         static_cast<int>(at.column()));
  }
  return value;
}

bool is_digit(char c) {
  const int code = char_code(c);
  return code >= 48 && code <= 57;
}

bool is_letter(char c) {
  const int code = char_code(c);
  return (code >= 65 && code <= 90) || (code >= 97 && code <= 122);
}

bool is_space(char c) {
  const int code = char_code(c);
  return code == 9 || code == 10 || code == 11 || code == 12 || code == 13 ||
         code == 32;
}

}  // namespace basic
