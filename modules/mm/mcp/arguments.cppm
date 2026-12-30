// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <span>
#include <string_view>

export module mm.mcp:arguments;

import mm.json;
import :status;

export namespace mm::mcp {

// The arguments object of one tools/call, read in place. It views the
// request's bytes, which the server owns, so it is valid only while the
// handler it was passed to runs. Each reader looks up a top-level member by
// its decoded name and changes its output only on Ok.
class Arguments {
public:
    Arguments() = default;                    // an empty object
    explicit Arguments(std::string_view object) : json_(object) {}

    [[nodiscard]] std::string_view json() const { return json_; }
    [[nodiscard]] bool has(std::string_view key) const;

    // Decodes a string member into out, without a terminator. On Ok length is
    // the byte count; on Overflow it is the count out would have needed.
    [[nodiscard]] Status string(std::string_view key, std::span<char> out,
                                std::size_t& length) const;
    // An integer member: no fraction or exponent, and within long long.
    [[nodiscard]] Status integer(std::string_view key, long long& value) const;
    // Any number member, integers included.
    [[nodiscard]] Status number(std::string_view key, double& value) const;
    [[nodiscard]] Status boolean(std::string_view key, bool& value) const;
    // An object member, as Arguments of its own over the same bytes.
    [[nodiscard]] Status object(std::string_view key, Arguments& value) const;

private:
    std::string_view json_ = "{}";
};

}

// Shared with the server partition, not exported.
namespace mm::mcp::detail {

// Whether the escaped bytes of a String or Key event decode to expected.
[[nodiscard]] bool escaped_equals(std::string_view escaped, std::string_view expected);

// Finds key among the top-level members of the object that object begins
// with. On Ok value is the first token of the member's value, with offsets
// into object; WrongType when object is not an object, NotFound when no
// member has that name, Malformed when the scanner refused it.
[[nodiscard]] Status find_member(std::string_view object, std::string_view key,
                                 mm::json::Event& value);

// The bytes of the container that text begins with, through its closing
// bracket; empty when text does not begin with a well-formed container.
[[nodiscard]] std::string_view container(std::string_view text);

}
