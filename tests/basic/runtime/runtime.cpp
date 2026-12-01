// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
import mm.test;
import basic.runtime;

namespace {

using mm::test::expect;
using namespace basic::runtime;

constexpr const char* nothing = "";

void the_constants_are_pinned() {
    expect(runtime_error_status == 70, "runtime_error_status is 70");
    expect(output_error_status == 74, "output_error_status is 74");
    expect(termination_mode == 0, "termination_mode is reporting");
    expect(termination_mode_reporting == 0, "reporting mode is 0");
    expect(termination_mode_trap == 1, "trap mode is 1");
    expect(int_min_value == (-2147483647 - 1), "int_min_value is -2147483648");
    expect(int_max_value == 2147483647, "int_max_value is 2147483647");
}

static_assert(runtime_error_status == 70);
static_assert(output_error_status == 74);
static_assert(termination_mode == termination_mode_reporting);
static_assert(termination_mode_trap == 1);
static_assert(int_min_value == -2147483648);
static_assert(int_max_value == 2147483647);

void addition_is_checked_and_performs() {
    expect(checked_add(100, 200, nothing, 0, 0) == 300, "a valid sum succeeds");
    expect(checked_add(int_max_value, -1, nothing, 0, 0) == int_max_value - 1,
           "near the max still succeeds");
}

void subtraction_is_checked_and_performs() {
    expect(checked_sub(100, 200, nothing, 0, 0) == -100, "a valid difference succeeds");
    expect(checked_sub(int_min_value, -1, nothing, 0, 0) == int_min_value + 1,
           "near the min still succeeds");
}

void multiplication_is_checked_and_performs() {
    expect(checked_mul(6, 7, nothing, 0, 0) == 42, "a valid product succeeds");
    expect(checked_mul(int_max_value, 1, nothing, 0, 0) == int_max_value,
           "near the max still succeeds");
}

void division_is_checked_and_performs() {
    expect(checked_div(20, 4, nothing, 0, 0) == 5, "a valid quotient succeeds");
    expect(checked_div(int_min_value, -2, nothing, 0, 0) == 1073741824,
           "INT_MIN divided by -2 still succeeds");
}

void remainder_is_checked_and_performs() {
    expect(checked_mod(20, 4, nothing, 0, 0) == 0, "a valid remainder succeeds");
    expect(checked_mod(int_min_value, 2, nothing, 0, 0) == 0,
           "INT_MIN modulo 2 still succeeds");
}

void negation_is_checked_and_performs() {
    expect(checked_neg(42, nothing, 0, 0) == -42, "a valid negation succeeds");
    expect(checked_neg(-42, nothing, 0, 0) == 42, "negating a negative succeeds");
}

void float_division_is_checked_and_performs() {
    expect(checked_fdiv(1.5f, 2.0f, nothing, 0, 0) == 0.75f, "a valid float quotient succeeds");
    expect(checked_fdiv(2.0f, 0.5f, nothing, 0, 0) == 4.0f, "a small divisor still works");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &the_constants_are_pinned},
    {"addition is checked and performs", &addition_is_checked_and_performs},
    {"subtraction is checked and performs", &subtraction_is_checked_and_performs},
    {"multiplication is checked and performs", &multiplication_is_checked_and_performs},
    {"division is checked and performs", &division_is_checked_and_performs},
    {"remainder is checked and performs", &remainder_is_checked_and_performs},
    {"negation is checked and performs", &negation_is_checked_and_performs},
    {"float division is checked and performs", &float_division_is_checked_and_performs},
};

const mm::test::registrar reg{"basic.runtime", cases};

}  // namespace
