// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

module mm.mcp;

import :status;
import :arguments;

import mm.json;

namespace mm::mcp::detail {

bool escaped_equals(std::string_view escaped, std::string_view expected) {
    if (escaped.find('\\') == std::string_view::npos) return escaped == expected;
    // A name with an escape is decoded first. Names longer than this buffer
    // are not names any caller here looks for.
    std::array<char, 128> decoded{};
    const auto result = mm::json::unescape(escaped, decoded);
    return result.status == mm::json::Status::Ok &&
           std::string_view{decoded.data(), result.count} == expected;
}

Status find_member(std::string_view object, std::string_view key, mm::json::Event& value) {
    mm::json::Scanner scanner{object};
    mm::json::Event event{};
    if (scanner.next(event) != mm::json::Status::Ok) return Status::Malformed;
    if (event.token != mm::json::Token::ObjectBegin) return Status::WrongType;
    const auto depth = event.depth;
    while (true) {
        if (scanner.next(event) != mm::json::Status::Ok) return Status::Malformed;
        if (event.token == mm::json::Token::ObjectEnd && event.depth == depth)
            return Status::NotFound;
        if (event.token != mm::json::Token::Key) return Status::Malformed;
        if (escaped_equals(object.substr(event.offset, event.length), key)) {
            mm::json::Event found{};
            if (scanner.next(found) != mm::json::Status::Ok) return Status::Malformed;
            value = found;
            return Status::Ok;
        }
        // After a key, skip passes over its value whatever it holds.
        if (scanner.skip() != mm::json::Status::Ok) return Status::Malformed;
    }
}

std::string_view container(std::string_view text) {
    mm::json::Scanner scanner{text};
    mm::json::Event event{};
    if (scanner.next(event) != mm::json::Status::Ok) return {};
    if (event.token != mm::json::Token::ObjectBegin &&
        event.token != mm::json::Token::ArrayBegin)
        return {};
    const auto depth = event.depth;
    while (true) {
        if (scanner.next(event) != mm::json::Status::Ok) return {};
        if ((event.token == mm::json::Token::ObjectEnd ||
             event.token == mm::json::Token::ArrayEnd) &&
            event.depth == depth)
            return text.substr(0, event.offset + 1);
    }
}

}  // namespace mm::mcp::detail

namespace mm::mcp {

bool Arguments::has(std::string_view key) const {
    mm::json::Event value{};
    return detail::find_member(json_, key, value) == Status::Ok;
}

Status Arguments::string(std::string_view key, std::span<char> out,
                         std::size_t& length) const {
    mm::json::Event value{};
    const auto found = detail::find_member(json_, key, value);
    if (found != Status::Ok) return found;
    if (value.token != mm::json::Token::String) return Status::WrongType;
    const auto decoded = mm::json::unescape(json_.substr(value.offset, value.length), out);
    if (decoded.status == mm::json::Status::Overflow) {
        length = decoded.count;
        return Status::Overflow;
    }
    if (decoded.status != mm::json::Status::Ok) return Status::Malformed;
    length = decoded.count;
    return Status::Ok;
}

Status Arguments::integer(std::string_view key, long long& value) const {
    mm::json::Event event{};
    const auto found = detail::find_member(json_, key, event);
    if (found != Status::Ok) return found;
    if (event.token != mm::json::Token::Integer) return Status::WrongType;
    long long parsed = 0;
    if (mm::json::integer(json_.substr(event.offset, event.length), parsed) !=
        mm::json::Status::Ok)
        return Status::Overflow;
    value = parsed;
    return Status::Ok;
}

Status Arguments::number(std::string_view key, double& value) const {
    mm::json::Event event{};
    const auto found = detail::find_member(json_, key, event);
    if (found != Status::Ok) return found;
    if (event.token != mm::json::Token::Integer && event.token != mm::json::Token::Number)
        return Status::WrongType;
    double parsed = 0;
    if (mm::json::number(json_.substr(event.offset, event.length), parsed) !=
        mm::json::Status::Ok)
        return Status::Overflow;
    value = parsed;
    return Status::Ok;
}

Status Arguments::boolean(std::string_view key, bool& value) const {
    mm::json::Event event{};
    const auto found = detail::find_member(json_, key, event);
    if (found != Status::Ok) return found;
    if (event.token == mm::json::Token::True) value = true;
    else if (event.token == mm::json::Token::False) value = false;
    else return Status::WrongType;
    return Status::Ok;
}

}  // namespace mm::mcp

namespace mm::mcp {

Status Arguments::object(std::string_view key, Arguments& value) const {
    mm::json::Event event{};
    const auto found = detail::find_member(json_, key, event);
    if (found != Status::Ok) return found;
    if (event.token != mm::json::Token::ObjectBegin) return Status::WrongType;
    const auto bytes = detail::container(json_.substr(event.offset));
    if (bytes.empty()) return Status::Malformed;
    value = Arguments{bytes};
    return Status::Ok;
}

}  // namespace mm::mcp
