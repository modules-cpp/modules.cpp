// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
import mm.test;
import basic;
import basic.runtime;

namespace {

using mm::test::expect;
using namespace basic;

bool same_text(const char* actual, const char* expected) {
    int i = 0;
    for (;; ++i) {
        const char a = actual[i];
        const char e = expected[i];
        if (a != e) return false;
        if (a == '\0') return true;
    }
}

void the_constants_are_pinned() {
    expect(string_capacity == 1024, "string_capacity is 1024");
    expect(status_code_count == 13, "status_code_count is 13");
    expect(int_min == (-2147483647 - 1), "int_min is -2147483648");
    expect(int_max == 2147483647, "int_max is 2147483647");
    expect(runtime_error_status == 70, "runtime_error_status is 70");
    expect(output_error_status == 74, "output_error_status is 74");
    expect(basic::runtime_error_status == basic::runtime::runtime_error_status,
           "runtime status is carried from basic.runtime");
}

static_assert(string_capacity == 1024);
static_assert(status_code_count == 13);
static_assert(int_max == 2147483647);

void a_string_appends_and_reports_length() {
    String text("hello");
    expect(text.length() == 5, "the literal copies in");
    expect(text.is_empty() == false, "a non-empty string is not empty");
    expect(text.capacity() == string_capacity, "capacity is the pinned limit");
    expect(text.append(" world").ok(), "appending fits");
    expect(text.length() == 11, "the appended text is in");
    expect(text.char_at(0).value() == 'h', "the first character is present");
}

void append_that_does_not_fit_leaves_the_string_unchanged() {
    String text;
    for (int i = 0; i < string_capacity; ++i) {
        (void)text.append('x');
    }
    expect(text.length() == string_capacity, "the string is full");
    const Status full = text.append('y');
    expect(full.ok() == false && full.code() == StatusCode::capacity,
           "one more character is a capacity failure");
    expect(text.length() == string_capacity, "and the string is unchanged");
}

void char_at_reports_the_range() {
    String text("abc");
    expect(text.char_at(0).value() == 'a', "index 0 is valid");
    expect(text.char_at(2).value() == 'c', "the last index is valid");
    const Status negative = text.char_at(-1).status();
    expect(negative.ok() == false && negative.code() == StatusCode::range,
           "a negative index is a range failure");
    const Status beyond = text.char_at(3).status();
    expect(beyond.ok() == false && beyond.code() == StatusCode::range,
           "an out-of-range index is a range failure");
}

void conversions_are_bounded() {
    expect(to_int(255) == 255, "to_int widens a byte");
    const ByteResult byte_ok = to_byte(200);
    expect(byte_ok.ok() && byte_ok.value() == 200, "to_byte accepts a byte");
    expect(to_byte(256).ok() == false, "to_byte refuses an excess value");
    expect(to_byte(-1).ok() == false, "to_byte refuses a negative value");
    expect(char_code('A') == 65, "char_code reads the code value");
    expect(to_char(65).value() == 'A', "to_char writes the code value back");
    expect(to_char(256).ok() == false, "to_char refuses an excess value");
}

void to_string_renders_ints() {
    expect(to_string(42).value().equals(String("42")), "to_string renders 42");
    expect(to_string(-2147483648).value().equals(String("-2147483648")),
           "to_string renders the min value");
    expect(to_string(0).value().equals(String("0")), "to_string renders zero");
}

void parse_int_reads_and_refuses() {
    expect(parse_int(String("42")).value() == 42, "a valid integer parses");
    expect(parse_int(String("-7")).value() == -7, "a negative integer parses");
    expect(parse_int(String("+13")).value() == 13, "a signed integer parses");
    expect(parse_int(String("-2147483648")).value() == -2147483648,
           "the min value parses");
    expect(parse_int(String("")).ok() == false, "an empty string is malformed");
    expect(parse_int(String("-")).ok() == false, "a bare sign is malformed");
    expect(parse_int(String("12x")).ok() == false, "trailing junk is malformed");
    expect(parse_int(String("2147483648")).status().code() == StatusCode::range,
           "an excess value is out of range");
}

void status_code_names_are_the_enumerators() {
    expect(same_text(detail::code_name(StatusCode::ok), "ok"), "ok is named ok");
    expect(same_text(detail::code_name(StatusCode::range), "range"), "range is named range");
    expect(same_text(detail::code_name(StatusCode::end_of_input), "end_of_input"),
           "end_of_input is named end_of_input");
    expect(same_text(detail::code_name(StatusCode::invalid_argument), "invalid_argument"),
           "invalid_argument is named invalid_argument");
}

void failure_and_result_constructors() {
    expect(failure(StatusCode::range).code() == StatusCode::range,
           "failure carries its code");
    expect(!failure(StatusCode::busy).ok(), "failure is not ok");
    const IntResult good{42};
    expect(good.ok() && good.value() == 42, "R{T} succeeds with the value");
    const IntResult bad{failure(StatusCode::range)};
    expect(!bad.ok() && bad.status().code() == StatusCode::range,
           "R{Status} fails with the status");
    expect(good.status().ok(), "status() of a successful result is ok");
    const IntResult passed_on{bad.status()};
    expect(passed_on.status().code() == StatusCode::range,
           "a failure passes on through R{r.status()}");
    const StringResult word{String{"w"}};
    expect(word.ok() && word.value().equals(String{"w"}), "StringResult{String} succeeds");
    const ByteResult byte_value{static_cast<byte>(3)};
    expect(byte_value.ok() && byte_value.value() == 3, "ByteResult{byte} succeeds");
}

void a_literal_keeps_its_full_extent() {
    const String with_zero{"A\0B"};
    expect(with_zero.length() == 3, "an interior zero counts toward the length");
    expect(with_zero.char_at(2).ok() && with_zero.char_at(2).value() == 'B',
           "the code unit after the interior zero is kept");
    String assigned;
    assigned = "x\0y\0";
    expect(assigned.length() == 4, "assignment keeps the full extent too");
}

void the_classifiers_are_ascii() {
    expect(is_digit('0') && is_digit('9') && !is_digit('a'), "digits are 0 to 9");
    expect(is_letter('A') && is_letter('z') && !is_letter('0'),
           "letters are A to Z and a to z");
    expect(is_space(' ') && is_space('\t') && is_space('\n') && !is_space('x'),
           "spaces are the ASCII space set");
}

void success_reports_ok() {
    expect(success().ok(), "success reports ok");
    expect(success().code() == StatusCode::ok, "success reports the ok code");
}

void a_string_equals_another() {
    expect(String("hello").equals(String("hello")), "equal strings compare equal");
    expect(!String("hello").equals(String("world")), "different strings do not");
    expect(!String("hello").equals(String("hello!")), "different lengths do not");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &the_constants_are_pinned},
    {"a string appends and reports length", &a_string_appends_and_reports_length},
    {"append that does not fit leaves the string unchanged",
     &append_that_does_not_fit_leaves_the_string_unchanged},
    {"char_at reports the range", &char_at_reports_the_range},
    {"conversions are bounded", &conversions_are_bounded},
    {"to_string renders ints", &to_string_renders_ints},
    {"parse_int reads and refuses", &parse_int_reads_and_refuses},
    {"status code names are the enumerators", &status_code_names_are_the_enumerators},
    {"failure and the result constructors", &failure_and_result_constructors},
    {"a literal keeps its full extent", &a_literal_keeps_its_full_extent},
    {"the classifiers are ascii", &the_classifiers_are_ascii},
    {"success reports ok", &success_reports_ok},
    {"a string equals another", &a_string_equals_another},
};

const mm::test::registrar reg{"basic", cases};

}  // namespace
