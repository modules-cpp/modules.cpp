// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

module mm.shell;

import :arithmetic;
import :state;
import mm.parse;

namespace mm::shell {
namespace {

constexpr auto signed_max = std::numeric_limits<std::int64_t>::max();
constexpr auto signed_min = std::numeric_limits<std::int64_t>::min();
constexpr auto negative_limit =
    static_cast<std::uint64_t>(signed_max) + 1;

[[nodiscard]] bool digit(char c) { return c >= '0' && c <= '9'; }

[[nodiscard]] bool name_first(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

[[nodiscard]] bool name_rest(char c) {
    return name_first(c) || digit(c);
}

// A shell decimal is digits alone: mm.parse also reads prefixes, blanks, and
// fractions, which the shell grammar refuses, so the digits are checked here
// and only the conversion is mm.parse's. The sign arrives separately, so the
// one magnitude only a negative value holds, 2^63, is recognised here.
[[nodiscard]] ArithmeticResult magnitude(std::string_view text,
                                          bool negative) {
    if (text.empty()) return {ArithmeticStatus::Syntax, 0, 0};
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (!digit(text[i])) return {ArithmeticStatus::Syntax, 0, i};
    }
    const auto num = mm::parse::parse_number(text);
    if (num.kind != mm::parse::NumberKind::Integer) {
        return {ArithmeticStatus::Syntax, 0, 0};
    }
    if (num.overflow) {
        auto digits = text;
        while (digits.size() > 1 && digits.front() == '0') digits.remove_prefix(1);
        if (negative && digits == "9223372036854775808") {
            return {ArithmeticStatus::Ok, signed_min, 0};
        }
        return {ArithmeticStatus::Range, 0, 0};
    }
    const auto value = static_cast<std::int64_t>(num.integer);
    return {ArithmeticStatus::Ok, negative ? -value : value, 0};
}

[[nodiscard]] std::uint64_t absolute(std::int64_t value) {
    if (value >= 0) return static_cast<std::uint64_t>(value);
    return static_cast<std::uint64_t>(-(value + 1)) + 1;
}

[[nodiscard]] ArithmeticResult add(std::int64_t a, std::int64_t b) {
    if ((b > 0 && a > signed_max - b) ||
        (b < 0 && a < signed_min - b)) {
        return {ArithmeticStatus::Range};
    }
    return {ArithmeticStatus::Ok, a + b};
}

[[nodiscard]] ArithmeticResult subtract(std::int64_t a,
                                         std::int64_t b) {
    if ((b < 0 && a > signed_max + b) ||
        (b > 0 && a < signed_min + b)) {
        return {ArithmeticStatus::Range};
    }
    return {ArithmeticStatus::Ok, a - b};
}

[[nodiscard]] ArithmeticResult multiply(std::int64_t a,
                                         std::int64_t b) {
    const bool negative = (a < 0) != (b < 0);
    const auto left = absolute(a);
    const auto right = absolute(b);
    const auto limit = negative ? negative_limit
                                : static_cast<std::uint64_t>(signed_max);
    if (right != 0 && left > limit / right) {
        return {ArithmeticStatus::Range};
    }
    const auto product = left * right;
    if (negative && product == negative_limit) {
        return {ArithmeticStatus::Ok, signed_min};
    }
    const auto signed_value = static_cast<std::int64_t>(product);
    return {ArithmeticStatus::Ok,
            negative ? -signed_value : signed_value};
}

[[nodiscard]] ArithmeticResult divide(std::int64_t a, std::int64_t b,
                                       bool remainder) {
    if (b == 0) return {ArithmeticStatus::DivideByZero};
    if (a == signed_min && b == -1) {
        return {ArithmeticStatus::Range};
    }
    return {ArithmeticStatus::Ok, remainder ? a % b : a / b};
}

class Expression {
public:
    Expression(std::string_view text, const ShellState& state)
        : text_(text), state_(state) {}

    [[nodiscard]] ArithmeticResult run() {
        const auto result = conditional();
        if (!result.ok()) return result;
        blanks();
        if (at_ != text_.size()) {
            return {ArithmeticStatus::Syntax, 0, at_};
        }
        return result;
    }

private:
    void blanks() {
        while (at_ < text_.size() &&
               (text_[at_] == ' ' || text_[at_] == '\t' ||
                text_[at_] == '\n')) ++at_;
    }

    // POSIX shell arithmetic, loosest binding first: ?:, ||, &&, |, ^, &,
    // == !=, < <= > >=, << >>, + -, * / %, then the unary operators.
    // Assignment operators are absent: the evaluator only reads variables.
    // The side ?:, &&, and || do not take is parsed but not evaluated, as
    // POSIX requires: inside it skipping_ is nonzero, and a division by zero,
    // an overflow, or an unset name under set -u is a value nobody reads
    // rather than an error. A syntax error there is still an error.

    // An evaluation failure inside a side not taken.
    [[nodiscard]] ArithmeticResult tolerate(ArithmeticResult result) const {
        if (skipping_ != 0 && (result.status == ArithmeticStatus::DivideByZero ||
                               result.status == ArithmeticStatus::Range ||
                               result.status == ArithmeticStatus::Unset)) {
            return {};
        }
        return result;
    }

    // True when the operator spelled op starts here, and not a longer one
    // that shares its first characters.
    [[nodiscard]] bool at_operator(std::string_view op,
                                   std::string_view longer = {}) {
        blanks();
        if (text_.substr(at_, op.size()) != op) return false;
        if (!longer.empty() && text_.substr(at_, longer.size()) == longer) {
            return false;
        }
        return true;
    }

    [[nodiscard]] ArithmeticResult conditional() {
        auto test = logical_or();
        if (!test.ok()) return test;
        if (!at_operator("?")) return test;
        ++at_;
        const bool take = test.value != 0;
        if (!take) ++skipping_;
        const auto chosen = conditional();
        if (!take) --skipping_;
        if (!chosen.ok()) return chosen;
        if (!at_operator(":")) return {ArithmeticStatus::Syntax, 0, at_};
        ++at_;
        if (take) ++skipping_;
        const auto other = conditional();
        if (take) --skipping_;
        if (!other.ok()) return other;
        return take ? chosen : other;
    }

    [[nodiscard]] ArithmeticResult logical_or() {
        auto left = logical_and();
        while (left.ok() && at_operator("||")) {
            at_ += 2;
            const bool decided = left.value != 0;
            if (decided) ++skipping_;
            const auto right = logical_and();
            if (decided) --skipping_;
            if (!right.ok()) return right;
            left.value = (left.value != 0 || right.value != 0) ? 1 : 0;
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult logical_and() {
        auto left = bit_or();
        while (left.ok() && at_operator("&&")) {
            at_ += 2;
            const bool decided = left.value == 0;
            if (decided) ++skipping_;
            const auto right = bit_or();
            if (decided) --skipping_;
            if (!right.ok()) return right;
            left.value = (left.value != 0 && right.value != 0) ? 1 : 0;
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult bit_or() {
        auto left = bit_xor();
        while (left.ok() && at_operator("|", "||")) {
            ++at_;
            const auto right = bit_xor();
            if (!right.ok()) return right;
            left.value = left.value | right.value;
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult bit_xor() {
        auto left = bit_and();
        while (left.ok() && at_operator("^")) {
            ++at_;
            const auto right = bit_and();
            if (!right.ok()) return right;
            left.value = left.value ^ right.value;
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult bit_and() {
        auto left = equality();
        while (left.ok() && at_operator("&", "&&")) {
            ++at_;
            const auto right = equality();
            if (!right.ok()) return right;
            left.value = left.value & right.value;
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult equality() {
        auto left = relational();
        while (left.ok()) {
            bool equal = false;
            if (at_operator("==")) {
                equal = true;
            } else if (!at_operator("!=")) {
                return left;
            }
            at_ += 2;
            const auto right = relational();
            if (!right.ok()) return right;
            left.value = (left.value == right.value) == equal ? 1 : 0;
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult relational() {
        auto left = shift();
        while (left.ok()) {
            int kind = 0;   // 1 <=, 2 >=, 3 <, 4 >
            if (at_operator("<=")) kind = 1;
            else if (at_operator(">=")) kind = 2;
            else if (at_operator("<", "<<")) kind = 3;
            else if (at_operator(">", ">>")) kind = 4;
            else return left;
            at_ += kind <= 2 ? 2 : 1;
            const auto right = shift();
            if (!right.ok()) return right;
            const auto a = left.value;
            const auto b = right.value;
            const bool truth = kind == 1 ? a <= b
                             : kind == 2 ? a >= b
                             : kind == 3 ? a < b
                                         : a > b;
            left.value = truth ? 1 : 0;
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult shift() {
        auto left = sum();
        while (left.ok()) {
            bool to_left = false;
            if (at_operator("<<")) {
                to_left = true;
            } else if (!at_operator(">>")) {
                return left;
            }
            const auto operator_at = at_;
            at_ += 2;
            const auto right = sum();
            if (!right.ok()) return right;
            if (right.value < 0 || right.value > 63) {
                if (skipping_ != 0) continue;
                return {ArithmeticStatus::Range, 0, operator_at};
            }
            const auto count = static_cast<unsigned int>(right.value);
            if (to_left) {
                // Shifting through the sign bit is undefined in C++; doing
                // it on the unsigned representation is what a shell gets.
                left.value = static_cast<std::int64_t>(
                    static_cast<std::uint64_t>(left.value) << count);
            } else {
                left.value = left.value >> count;
            }
        }
        return left;
    }

    [[nodiscard]] ArithmeticResult sum() {
        auto left = product();
        if (!left.ok()) return left;
        while (true) {
            blanks();
            if (at_ == text_.size() ||
                (text_[at_] != '+' && text_[at_] != '-')) return left;
            const auto operation = text_[at_++];
            const auto right = product();
            if (!right.ok()) return right;
            left = tolerate(operation == '+' ? add(left.value, right.value)
                                             : subtract(left.value, right.value));
            if (!left.ok()) {
                left.issue_offset = at_;
                return left;
            }
        }
    }

    [[nodiscard]] ArithmeticResult product() {
        auto left = unary();
        if (!left.ok()) return left;
        while (true) {
            blanks();
            if (at_ == text_.size() ||
                (text_[at_] != '*' && text_[at_] != '/' &&
                 text_[at_] != '%')) return left;
            const auto operation = text_[at_++];
            const auto right = unary();
            if (!right.ok()) return right;
            left = tolerate(operation == '*'
                                ? multiply(left.value, right.value)
                                : divide(left.value, right.value,
                                         operation == '%'));
            if (!left.ok()) {
                left.issue_offset = at_;
                return left;
            }
        }
    }

    [[nodiscard]] ArithmeticResult unary() {
        blanks();
        if (at_ == text_.size()) {
            return {ArithmeticStatus::Syntax, 0, at_};
        }
        if (text_[at_] == '!' &&
            (at_ + 1 >= text_.size() || text_[at_ + 1] != '=')) {
            ++at_;
            auto result = unary();
            if (!result.ok()) return result;
            result.value = result.value == 0 ? 1 : 0;
            return result;
        }
        if (text_[at_] == '~') {
            ++at_;
            auto result = unary();
            if (!result.ok()) return result;
            result.value = ~result.value;
            return result;
        }
        if (text_[at_] == '+' || text_[at_] == '-') {
            const bool negative = text_[at_++] == '-';
            const auto sign_at = at_ - 1;
            blanks();
            if (at_ < text_.size() && digit(text_[at_])) {
                const auto start = at_;
                while (at_ < text_.size() && digit(text_[at_])) ++at_;
                auto result = magnitude(text_.substr(start, at_ - start),
                                        negative);
                result.issue_offset += start;
                return result;
            }
            auto result = unary();
            if (!result.ok() || !negative) return result;
            if (result.value == signed_min) {
                if (skipping_ != 0) return {};
                return {ArithmeticStatus::Range, 0, sign_at};
            }
            result.value = -result.value;
            return result;
        }
        return primary();
    }

    [[nodiscard]] ArithmeticResult primary() {
        blanks();
        if (at_ == text_.size()) {
            return {ArithmeticStatus::Syntax, 0, at_};
        }
        if (text_[at_] == '(') {
            ++at_;
            const auto result = conditional();
            if (!result.ok()) return result;
            blanks();
            if (at_ == text_.size() || text_[at_] != ')') {
                return {ArithmeticStatus::Syntax, 0, at_};
            }
            ++at_;
            return result;
        }
        if (digit(text_[at_])) {
            const auto start = at_;
            while (at_ < text_.size() && digit(text_[at_])) ++at_;
            auto result = magnitude(text_.substr(start, at_ - start), false);
            result.issue_offset += start;
            return result;
        }
        if (name_first(text_[at_])) {
            const auto start = at_++;
            while (at_ < text_.size() && name_rest(text_[at_])) ++at_;
            const auto name = text_.substr(start, at_ - start);
            const auto value = state_.lookup(name);
            if (!value.found) {
                if (state_.nounset && skipping_ == 0) {
                    return {ArithmeticStatus::Unset, 0, start};
                }
                return {};
            }
            if (value.value.empty()) return {};
            auto parsed = parse_decimal(value.value);
            parsed.issue_offset = start;
            return parsed;
        }
        return {ArithmeticStatus::Syntax, 0, at_};
    }

    std::string_view text_;
    const ShellState& state_;
    std::size_t at_ = 0;
    unsigned int skipping_ = 0;   // inside a side ?:, &&, or || does not take
};

}  // namespace

ArithmeticResult parse_decimal(std::string_view text) {
    bool negative = false;
    std::size_t at = 0;
    if (!text.empty() && (text[0] == '+' || text[0] == '-')) {
        negative = text[0] == '-';
        at = 1;
    }
    auto result = magnitude(text.substr(at), negative);
    result.issue_offset += at;
    return result;
}

ArithmeticResult evaluate_arithmetic(std::string_view expression,
                                      const ShellState& state) {
    Expression parser{expression, state};
    return parser.run();
}

NumericTestResult numeric_test(NumericOperator operation,
                                std::string_view left,
                                std::string_view right) {
    const auto a = parse_decimal(left);
    if (!a.ok()) return {a.status, false};
    const auto b = parse_decimal(right);
    if (!b.ok()) return {b.status, false};
    bool value = false;
    switch (operation) {
        case NumericOperator::Eq: value = a.value == b.value; break;
        case NumericOperator::Ne: value = a.value != b.value; break;
        case NumericOperator::Lt: value = a.value < b.value; break;
        case NumericOperator::Le: value = a.value <= b.value; break;
        case NumericOperator::Gt: value = a.value > b.value; break;
        case NumericOperator::Ge: value = a.value >= b.value; break;
    }
    return {ArithmeticStatus::Ok, value};
}

}  // namespace mm::shell
