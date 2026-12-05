// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
// A stand-in console carries the stream tests, and keeps the exit-time
// output check of basic.stdio satisfied.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

import mm.stdio;
import mm.test;
import basic;
import basic.stdio;
import basic.math;

namespace {

using mm::test::expect;

class StandConsole : public mm::stdio::Console {
public:
    [[nodiscard]] mm::stdio::Status initialize() override { return mm::stdio::Status::Ok; }
    [[nodiscard]] mm::stdio::Status write(std::span<const std::byte> data,
                                          std::size_t& written) override {
        accepted.insert(accepted.end(), data.begin(), data.end());
        written = data.size();
        return mm::stdio::Status::Ok;
    }
    [[nodiscard]] mm::stdio::Status read(std::span<std::byte> data,
                                         std::size_t& count) override {
        std::size_t take = pending.size() - consumed;
        if (take > data.size()) take = data.size();
        for (std::size_t i = 0; i < take; ++i) data[i] = pending[consumed + i];
        consumed += take;
        count = take;
        return mm::stdio::Status::Ok;
    }
    [[nodiscard]] mm::stdio::Status flush() override { return mm::stdio::Status::Ok; }

    std::vector<std::byte> accepted;
    std::vector<std::byte> pending;
    std::size_t consumed = 0;
};

StandConsole stand;

struct Register {
    Register() { mm::stdio::set_console(stand); }
};

const Register registered;

void offer_bytes(const char* text) {
    stand.pending.clear();
    stand.consumed = 0;
    for (const char* p = text; *p != '\0'; ++p)
        stand.pending.push_back(static_cast<std::byte>(*p));
}

std::string accepted() {
    std::string text;
    for (const auto b : stand.accepted) text.push_back(static_cast<char>(b));
    return text;
}

bool text_is(const basic::StringResult& result, const char* expected) {
    if (!result.ok()) return false;
    const basic::String& text = result.value();
    int i = 0;
    for (; expected[i] != '\0'; ++i) {
        if (i >= text.length() || basic::detail::data(text)[i] != expected[i]) return false;
    }
    return i == text.length();
}

void output_uses_the_spec_format() {
    using basic::math::to_string;
    expect(text_is(to_string(1.0f), "1.0"), "an integral value gets .0");
    expect(text_is(to_string(0.1f), "0.1"), "a value below 1 starts with 0.");
    expect(text_is(to_string(100000.0f), "100000.0"), "fixed notation up to e = 15");
    expect(text_is(to_string(-0.0f), "-0.0"), "negative zero keeps its sign");
    expect(text_is(to_string(0.0f), "0.0"), "zero is 0.0");
    expect(text_is(to_string(1.0e20f), "1.0e+20"), "scientific above e = 15");
    expect(text_is(to_string(1.5e-7f), "1.5e-07"), "scientific below e = -5");
    expect(text_is(to_string(0.00001f), "0.00001"), "fixed notation down to e = -5");
    expect(text_is(to_string(2.5f), "2.5"), "a fraction is exact");
}

// Run-time zero, so the special values are computed, not folded.
volatile float runtime_zero = 0.0f;

void special_values_are_named() {
    using basic::math::to_string;
    const float zero = runtime_zero;
    expect(text_is(to_string(1.0f / zero), "inf"), "infinity is written inf");
    expect(text_is(to_string(-1.0f / zero), "-inf"), "negative infinity is -inf");
    expect(text_is(to_string(zero / zero), "nan"), "NaN is written nan");
}

void input_follows_the_grammar() {
    using basic::math::parse_float;
    expect(parse_float("42").ok() && parse_float("42").value() == 42.0f, "an integer token reads");
    expect(parse_float("+1.5").value() == 1.5f, "a leading plus is accepted");
    expect(parse_float("-2.5e2").value() == -250.0f, "an exponent is accepted");
    expect(parse_float("1E3").value() == 1000.0f, "an uppercase E is accepted");
    expect(parse_float("1.").status().code() == basic::StatusCode::format, "1. is malformed");
    expect(parse_float(".5").status().code() == basic::StatusCode::format, ".5 is malformed");
    expect(parse_float("inf").status().code() == basic::StatusCode::format, "inf is malformed");
    expect(parse_float("nan").status().code() == basic::StatusCode::format, "nan is malformed");
    expect(parse_float("0x1p3").status().code() == basic::StatusCode::format, "hex is malformed");
    expect(parse_float(" 1").status().code() == basic::StatusCode::format,
           "leading whitespace is malformed");
    expect(parse_float("1e39").status().code() == basic::StatusCode::range, "overflow is range");
    expect(parse_float("1e-60").status().code() == basic::StatusCode::range,
           "a nonzero token that rounds to zero is range");
}

void conversions_are_bounded() {
    using namespace basic::math;
    expect(to_float(3) == 3.0f, "to_float is exact for small ints");
    expect(truncate_to_int(-2.7f).value() == -2, "truncate goes toward zero");
    expect(round_to_int(2.5f).value() == 3, "round takes halves away from zero");
    expect(round_to_int(-2.5f).value() == -3, "round takes negative halves away from zero");
    expect(truncate_to_int(3.0e9f).status().code() == basic::StatusCode::range,
           "a value outside int is range");
    const float zero = runtime_zero;
    expect(is_nan(zero / zero) && !is_nan(1.0f), "is_nan");
    expect(is_finite(1.0f) && !is_finite(1.0f / zero), "is_finite");
}

void float_result_constructors() {
    using basic::math::FloatResult;
    const FloatResult good{1.5f};
    expect(good.ok() && good.value() == 1.5f, "FloatResult{value} succeeds");
    const FloatResult bad{basic::failure(basic::StatusCode::range)};
    expect(!bad.ok() && bad.status().code() == basic::StatusCode::range,
           "FloatResult{status} fails");
}

void functions_return_ieee_values() {
    using namespace basic::math;
    expect(basic::math::abs(-2.0f) == 2.0f, "abs");
    expect(basic::math::floor(2.7f) == 2.0f && basic::math::ceil(2.1f) == 3.0f, "floor and ceil");
    expect(basic::math::sqrt(9.0f) == 3.0f, "sqrt is correctly rounded");
    expect(basic::math::pow(2.0f, 10.0f) == 1024.0f, "pow");
    expect(basic::math::pow(0.0f, 0.0f) == 1.0f && basic::math::pow(0.0f, -0.0f) == 1.0f,
           "a zero exponent of either sign is not negative");
    expect(basic::math::pi > 3.14159f && basic::math::pi < 3.14160f, "pi");
}

void float_streams_through_stdio() {
    using namespace basic::stdio;
    // Reselected here: a lane that binds a console provider registers it at
    // static initialization too, in an order a test may not rely on.
    mm::stdio::set_console(stand);
    stand.accepted.clear();
    out << 2.5f << " " << basic::math::FloatResult{1.0e20f} << " "
        << basic::math::FloatResult{basic::failure(basic::StatusCode::range)};
    static_cast<void>(out.flush());
    expect(accepted() == "2.5 1.0e+20 range", "float and FloatResult insert in the spec format");

    offer_bytes("1.25 x\n");
    float value = 0.0f;
    in >> value;
    expect(status(in).ok() && value == 1.25f, "a float extracts");
    in >> value;
    expect(status(in).code() == basic::StatusCode::format, "a malformed float leaves in failed");
    expect(value == 1.25f, "a failed extraction leaves its target unchanged");
    expect(clear_input(in).ok(), "clear_input recovers");

    offer_bytes("3.5\n");
    const auto read = basic::math::read_float(in);
    expect(read.ok() && read.value() == 3.5f, "read_float reads a token");
}

const mm::test::case_ cases[] = {
    {"output uses the spec format", &output_uses_the_spec_format},
    {"special values are named", &special_values_are_named},
    {"input follows the grammar", &input_follows_the_grammar},
    {"conversions are bounded", &conversions_are_bounded},
    {"FloatResult constructors", &float_result_constructors},
    {"functions return IEEE values", &functions_return_ieee_values},
    {"float streams through stdio", &float_streams_through_stdio},
};

const mm::test::registrar reg{"basic.math", cases};

}  // namespace
