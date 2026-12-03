// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <charconv>
#include <cmath>
#include <source_location>
#include <string_view>
#include <system_error>

module basic.math;

// The bodies of spec 25.

namespace basic::math {
namespace {

// Spec 25.6: the output text of a float, written into `out`, which holds at
// least 64 characters.  Returns the length.
int render_float(float value, char* out) {
  int at = 0;
  if (std::isnan(value)) {
    out[at++] = 'n'; out[at++] = 'a'; out[at++] = 'n';
    return at;
  }
  if (std::signbit(value)) {
    out[at++] = '-';
    value = -value;
  }
  if (std::isinf(value)) {
    out[at++] = 'i'; out[at++] = 'n'; out[at++] = 'f';
    return at;
  }
  if (value == 0.0f) {
    out[at++] = '0'; out[at++] = '.'; out[at++] = '0';
    return at;
  }

  // The shortest digit string that reads back as the same float, in
  // scientific form "d[.ddd]e[+-]xx".
  char sci[64];
  const auto converted = std::to_chars(sci, sci + sizeof(sci), value,
                                       std::chars_format::scientific);
  const int sci_length = static_cast<int>(converted.ptr - sci);
  char digits[32];
  int count = 0;
  int i = 0;
  for (; i < sci_length && sci[i] != 'e'; ++i) {
    if (sci[i] != '.') digits[count++] = sci[i];
  }
  int exponent = 0;
  bool exponent_negative = false;
  for (++i; i < sci_length; ++i) {
    if (sci[i] == '-') exponent_negative = true;
    else if (sci[i] >= '0' && sci[i] <= '9') exponent = exponent * 10 + (sci[i] - '0');
  }
  if (exponent_negative) exponent = -exponent;

  if (exponent >= -5 && exponent <= 15) {
    if (exponent >= 0) {
      // Integral part: the first exponent + 1 digits, padded with zeros.
      for (int d = 0; d <= exponent; ++d) {
        out[at++] = d < count ? digits[d] : '0';
      }
      out[at++] = '.';
      if (count > exponent + 1) {
        for (int d = exponent + 1; d < count; ++d) out[at++] = digits[d];
      } else {
        out[at++] = '0';
      }
    } else {
      out[at++] = '0';
      out[at++] = '.';
      for (int z = 0; z < -exponent - 1; ++z) out[at++] = '0';
      for (int d = 0; d < count; ++d) out[at++] = digits[d];
    }
    return at;
  }

  out[at++] = digits[0];
  out[at++] = '.';
  if (count > 1) {
    for (int d = 1; d < count; ++d) out[at++] = digits[d];
  } else {
    out[at++] = '0';
  }
  out[at++] = 'e';
  out[at++] = exponent < 0 ? '-' : '+';
  int magnitude = exponent < 0 ? -exponent : exponent;
  char reversed[8];
  int places = 0;
  do {
    reversed[places++] = static_cast<char>('0' + magnitude % 10);
    magnitude /= 10;
  } while (magnitude != 0);
  if (places < 2) reversed[places++] = '0';
  while (places > 0) out[at++] = reversed[--places];
  return at;
}

bool is_decimal_digit(char c) { return c >= '0' && c <= '9'; }

// Spec 25.6: the input grammar.  Returns false for anything else.
bool matches_grammar(std::string_view text) {
  std::size_t at = 0;
  if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
  const std::size_t integral_start = at;
  while (at < text.size() && is_decimal_digit(text[at])) ++at;
  if (at == integral_start) return false;
  if (at < text.size() && text[at] == '.') {
    ++at;
    const std::size_t fraction_start = at;
    while (at < text.size() && is_decimal_digit(text[at])) ++at;
    if (at == fraction_start) return false;
  }
  if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
    ++at;
    if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
    const std::size_t exponent_start = at;
    while (at < text.size() && is_decimal_digit(text[at])) ++at;
    if (at == exponent_start) return false;
  }
  return at == text.size();
}

bool has_nonzero_digit(std::string_view text) {
  for (const char c : text) {
    if (c == 'e' || c == 'E') return false;
    if (c >= '1' && c <= '9') return true;
  }
  return false;
}

basic::IntResult range_failure() {
  return basic::IntResult{basic::failure(basic::StatusCode::range)};
}

bool fits_int(float whole) {
  return whole >= -2147483648.0f && whole < 2147483648.0f;
}

}  // namespace

float to_float(int value) { return static_cast<float>(value); }

basic::IntResult truncate_to_int(float value) {
  if (!std::isfinite(value)) return range_failure();
  const float whole = std::trunc(value);
  if (!fits_int(whole)) return range_failure();
  return basic::IntResult{static_cast<int>(whole)};
}

basic::IntResult round_to_int(float value) {
  if (!std::isfinite(value)) return range_failure();
  const float whole = std::round(value);  // halves away from zero
  if (!fits_int(whole)) return range_failure();
  return basic::IntResult{static_cast<int>(whole)};
}

basic::StringResult to_string(float value) {
  char text[64];
  const int length = render_float(value, text);
  if (length > basic::string_capacity) {
    return basic::StringResult{basic::failure(basic::StatusCode::capacity)};
  }
  basic::String result;
  for (int i = 0; i < length; ++i) {
    static_cast<void>(result.append(text[i]));
  }
  return basic::StringResult{result};
}

FloatResult parse_float(const basic::String& text) {
  const std::string_view view(basic::detail::data(text),
                              static_cast<std::size_t>(text.length()));
  if (!matches_grammar(view)) {
    return FloatResult{basic::failure(basic::StatusCode::format)};
  }
  // std::from_chars takes no leading '+'.
  const std::string_view digits = view[0] == '+' ? view.substr(1) : view;
  float value = 0.0f;
  const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(),
                                      value, std::chars_format::general);
  if (parsed.ec == std::errc::result_out_of_range) {
    return FloatResult{basic::failure(basic::StatusCode::range)};
  }
  if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size()) {
    return FloatResult{basic::failure(basic::StatusCode::format)};
  }
  if (!std::isfinite(value) || (value == 0.0f && has_nonzero_digit(digits))) {
    return FloatResult{basic::failure(basic::StatusCode::range)};
  }
  return FloatResult{value};
}

FloatResult read_float(basic::stdio::Stream& s) {
  const auto word = basic::stdio::read_word(s);
  if (!word.ok()) {
    return FloatResult{word.status()};
  }
  return parse_float(word.value());
}

bool is_nan(float value) { return std::isnan(value); }
bool is_finite(float value) { return std::isfinite(value); }

float abs(float value) { return std::fabs(value); }
float floor(float value) { return std::floor(value); }
float ceil(float value) { return std::ceil(value); }
float sqrt(float value) { return std::sqrt(value); }

float pow(float base, float exponent, std::source_location at) {
  // Spec 25.5: a zero base with a strictly negative exponent is a division
  // by zero, a checked runtime error; -0.0f is not negative.
  if (base == 0.0f && exponent < 0.0f) {
    basic::runtime::fail(basic::runtime::Check_Kind::pow_zero_negative,
                         at.file_name(), static_cast<int>(at.line()),
                         static_cast<int>(at.column()));
  }
  return std::pow(base, exponent);
}

float sin(float value) { return std::sin(value); }
float cos(float value) { return std::cos(value); }
float tan(float value) { return std::tan(value); }
float atan2(float y, float x) { return std::atan2(y, x); }

}  // namespace basic::math

namespace basic::stdio {

Stream& operator<<(Stream& s, float value) {
  char text[64];
  const int length = basic::math::render_float(value, text);
  static_cast<void>(s.write(std::string_view(text, static_cast<std::size_t>(length))));
  return s;
}

Stream& operator<<(Stream& s, const basic::math::FloatResult& result) {
  if (!result.ok()) {
    static_cast<void>(s.write(basic::detail::code_name(result.status().code())));
    return s;
  }
  return s << result.value();
}

Stream& operator>>(Stream& s, float& value) {
  if (s.kind_ != StreamKind::in) return s;
  basic::String token;
  const auto status = detail::extract_token(s, token);
  if (!status.ok()) {
    detail::record_extraction_failure(s, status);
    return s;
  }
  const auto parsed = basic::math::parse_float(token);
  if (!parsed.ok()) {
    detail::record_extraction_failure(s, parsed.status());
    return s;
  }
  value = parsed.value();
  return s;
}

}  // namespace basic::stdio
