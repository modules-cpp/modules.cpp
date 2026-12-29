// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <array>
#include <charconv>
#include <cstddef>
#include <span>
#include <string_view>

module mm.mcp;

import mm.json;
import mm.stdio;
import :status;
import :arguments;
import :server;

namespace mm::mcp {

namespace {

// JSON-RPC 2.0's reserved codes, the ones this server answers.
constexpr int parse_error = -32700;
constexpr int invalid_request = -32600;
constexpr int method_not_found = -32601;
constexpr int invalid_params = -32602;

constexpr std::string_view null_id = "null";
constexpr std::string_view default_schema = R"({"type":"object"})";

// How many times in a row a console may accept nothing before the reply is
// abandoned. A console that cannot take bytes says so with zero rather than
// blocking, so without a bound a vanished reader would hold the server here.
constexpr unsigned int write_attempts = 1000;

// The bytes of the container that text begins with, through its closing
// bracket; empty when text does not begin with a well-formed container.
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

// Whether text is exactly one JSON value, and what its first token is.
bool well_formed(std::string_view text, mm::json::Token& first) {
    mm::json::Scanner scanner{text};
    mm::json::Event event{};
    if (scanner.next(event) != mm::json::Status::Ok) return false;
    first = event.token;
    while (event.token != mm::json::Token::End)
        if (scanner.next(event) != mm::json::Status::Ok) return false;
    return true;
}

bool blank(std::string_view text) {
    for (const char ch : text)
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') return false;
    return true;
}

// A member that is a string equal to expected once decoded.
bool member_is(std::string_view object, std::string_view key, std::string_view expected) {
    mm::json::Event value{};
    return detail::find_member(object, key, value) == Status::Ok &&
           value.token == mm::json::Token::String &&
           detail::escaped_equals(object.substr(value.offset, value.length), expected);
}

}  // namespace

Server::Server(std::span<Tool> tools, std::span<char> line, mm::stdio::Console& console)
    : tools_(tools), line_(line), console_(console) {}

Status Server::add_tool(const Tool& tool) {
    if (tool.name.empty() || tool.handler == nullptr) return Status::BadArgument;
    if (!tool.input_schema.empty()) {
        mm::json::Token first = mm::json::Token::End;
        if (!well_formed(tool.input_schema, first) || first != mm::json::Token::ObjectBegin)
            return Status::BadArgument;
    }
    for (std::size_t i = 0; i < count_; ++i)
        if (tools_[i].name == tool.name) return Status::Duplicate;
    if (count_ == tools_.size()) return Status::TooMany;
    tools_[count_++] = tool;
    return Status::Ok;
}

const Tool* Server::find_tool(std::string_view escaped_name) const {
    for (std::size_t i = 0; i < count_; ++i)
        if (detail::escaped_equals(escaped_name, tools_[i].name)) return &tools_[i];
    return nullptr;
}

// ---------------------------------------------------------------------------
// Input.

Status Server::poll_once(bool& idle) {
    std::array<std::byte, 64> chunk{};
    std::size_t count = 0;
    const auto status = console_.read(chunk, count);
    if (status == mm::stdio::Status::EndOfInput) {
        // A last message the client did not end with a newline.
        if (length_ != 0 || discarding_) {
            if (finish_line() != Status::Ok) return Status::TransportError;
        }
        return Status::EndOfInput;
    }
    if (status != mm::stdio::Status::Ok || count > chunk.size()) return Status::TransportError;
    idle = count == 0;
    for (std::size_t i = 0; i < count; ++i)
        if (take(static_cast<char>(chunk[i])) != Status::Ok) return Status::TransportError;
    return Status::Ok;
}

Status Server::take(char ch) {
    if (ch == '\n') return finish_line();
    if (discarding_) return Status::Ok;
    if (length_ == line_.size()) {
        discarding_ = true;
        return Status::Ok;
    }
    line_[length_++] = ch;
    return Status::Ok;
}

Status Server::finish_line() {
    if (discarding_) {
        discarding_ = false;
        length_ = 0;
        return reply_error(null_id, invalid_request, "Request too large");
    }
    std::string_view message{line_.data(), length_};
    length_ = 0;
    if (!message.empty() && message.back() == '\r') message.remove_suffix(1);
    return handle(message);
}

Status Server::poll() {
    while (true) {
        bool idle = false;
        const auto status = poll_once(idle);
        if (status != Status::Ok || idle) return status;
    }
}

Status Server::run() {
    while (true) {
        bool idle = false;
        const auto status = poll_once(idle);
        if (status == Status::EndOfInput) return Status::Ok;
        if (status != Status::Ok) return status;
        // Ok and Timeout both mean read again; Unsupported means this console
        // cannot wait, so the loop polls instead.
        if (idle) (void)console_.wait_readable(100);
    }
}

// ---------------------------------------------------------------------------
// Dispatch.

Status Server::handle(std::string_view message) {
    out_used_ = 0;
    write_failed_ = false;
    if (blank(message)) return Status::Ok;

    mm::json::Token first = mm::json::Token::End;
    if (!well_formed(message, first)) return reply_error(null_id, parse_error, "Parse error");
    // A batch is an array; the 2025-06-18 revision no longer allows them.
    if (first != mm::json::Token::ObjectBegin)
        return reply_error(null_id, invalid_request, "Invalid Request");

    mm::json::Event value{};
    std::string_view id = null_id;
    bool request = false;
    if (detail::find_member(message, "id", value) == Status::Ok) {
        if (value.token == mm::json::Token::String)
            id = message.substr(value.offset - 1, value.length + 2);  // with its quotes
        else if (value.token == mm::json::Token::Integer)
            id = message.substr(value.offset, value.length);
        else
            return reply_error(null_id, invalid_request, "Invalid Request");
        request = true;
    }
    if (!member_is(message, "jsonrpc", "2.0"))
        return reply_error(id, invalid_request, "Invalid Request");

    const auto method_found = detail::find_member(message, "method", value);
    if (method_found == Status::NotFound) {
        // A response to a request this server never sends: nothing to say.
        mm::json::Event ignored{};
        if (detail::find_member(message, "result", ignored) == Status::Ok ||
            detail::find_member(message, "error", ignored) == Status::Ok)
            return Status::Ok;
        return reply_error(id, invalid_request, "Invalid Request");
    }
    if (method_found != Status::Ok || value.token != mm::json::Token::String)
        return reply_error(id, invalid_request, "Invalid Request");
    const auto method = message.substr(value.offset, value.length);

    std::string_view params = "{}";
    if (detail::find_member(message, "params", value) == Status::Ok) {
        if (value.token != mm::json::Token::ObjectBegin &&
            value.token != mm::json::Token::ArrayBegin)
            return reply_error(id, invalid_request, "Invalid Request");
        params = container(message.substr(value.offset));
    }

    if (!request) {
        // Notifications are never answered. Only this one changes anything.
        if (detail::escaped_equals(method, "notifications/initialized")) initialized_ = true;
        return Status::Ok;
    }
    if (detail::escaped_equals(method, "initialize")) return answer_initialize(id, params);
    if (detail::escaped_equals(method, "ping")) {
        reply_begin(id);
        write_raw("{}");
        return reply_end();
    }
    if (detail::escaped_equals(method, "tools/list")) return answer_tools_list(id);
    if (detail::escaped_equals(method, "tools/call")) return answer_tools_call(id, params);
    return reply_error(id, method_not_found, "Method not found");
}

Status Server::answer_initialize(std::string_view id, std::string_view params) {
    // Answer in the client's revision when it is one this server speaks,
    // otherwise in this server's own, as the lifecycle prescribes.
    std::string_view version = protocol_version;
    for (const auto candidate : protocol_versions)
        if (member_is(params, "protocolVersion", candidate)) version = candidate;
    reply_begin(id);
    write_raw(R"({"protocolVersion":)");
    write_string(version);
    write_raw(R"(,"capabilities":{"tools":{"listChanged":false}},"serverInfo":{"name":)");
    write_string(identity_.name);
    write_raw(R"(,"version":)");
    write_string(identity_.version);
    write_byte('}');
    if (!identity_.instructions.empty()) {
        write_raw(R"(,"instructions":)");
        write_string(identity_.instructions);
    }
    write_byte('}');
    return reply_end();
}

Status Server::answer_tools_list(std::string_view id) {
    reply_begin(id);
    write_raw(R"({"tools":[)");
    for (std::size_t i = 0; i < count_; ++i) {
        const auto& tool = tools_[i];
        if (i != 0) write_byte(',');
        write_raw(R"({"name":)");
        write_string(tool.name);
        if (!tool.description.empty()) {
            write_raw(R"(,"description":)");
            write_string(tool.description);
        }
        write_raw(R"(,"inputSchema":)");
        write_raw(tool.input_schema.empty() ? default_schema : tool.input_schema);
        write_byte('}');
    }
    write_raw("]}");
    return reply_end();
}

Status Server::answer_tools_call(std::string_view id, std::string_view params) {
    mm::json::Event value{};
    if (detail::find_member(params, "name", value) != Status::Ok ||
        value.token != mm::json::Token::String)
        return reply_error(id, invalid_params, "Invalid params");
    const auto* tool = find_tool(params.substr(value.offset, value.length));
    if (tool == nullptr) return reply_error(id, invalid_params, "Unknown tool");

    Arguments arguments{};
    const auto found = detail::find_member(params, "arguments", value);
    if (found == Status::Ok) {
        if (value.token != mm::json::Token::ObjectBegin)
            return reply_error(id, invalid_params, "Invalid params");
        arguments = Arguments{container(params.substr(value.offset))};
    } else if (found != Status::NotFound) {
        return reply_error(id, invalid_params, "Invalid params");
    }

    const auto result = tool->handler(arguments, tool->context);
    reply_begin(id);
    write_raw(R"({"content":[{"type":"text","text":)");
    write_string(result.text);
    write_raw(R"(}],"isError":)");
    write_raw(result.is_error ? "true" : "false");
    write_byte('}');
    return reply_end();
}

// ---------------------------------------------------------------------------
// Output.

void Server::reply_begin(std::string_view id_token) {
    write_raw(R"({"jsonrpc":"2.0","id":)");
    write_raw(id_token);
    write_raw(R"(,"result":)");
}

Status Server::reply_end() {
    write_raw("}\n");
    drain();
    // A console that cannot flush has nothing held back.
    const auto flushed = console_.flush();
    if (flushed != mm::stdio::Status::Ok && flushed != mm::stdio::Status::Unsupported)
        write_failed_ = true;
    return write_failed_ ? Status::TransportError : Status::Ok;
}

Status Server::reply_error(std::string_view id_token, int code, std::string_view message) {
    out_used_ = 0;
    write_failed_ = false;
    write_raw(R"({"jsonrpc":"2.0","id":)");
    write_raw(id_token);
    write_raw(R"(,"error":{"code":)");
    std::array<char, 16> digits{};
    const auto converted = std::to_chars(digits.data(), digits.data() + digits.size(), code);
    write_raw({digits.data(), static_cast<std::size_t>(converted.ptr - digits.data())});
    write_raw(R"(,"message":)");
    write_string(message);
    write_byte('}');
    return reply_end();
}

void Server::write_byte(char ch) {
    if (out_used_ == out_.size()) drain();
    out_[out_used_++] = ch;
}

void Server::write_raw(std::string_view text) {
    for (const char ch : text) write_byte(ch);
}

// A JSON string: quotes, backslash, and every control character escaped;
// other bytes, UTF-8 included, written as they are.
void Server::write_string(std::string_view text) {
    constexpr std::string_view hex = "0123456789abcdef";
    write_byte('"');
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"': write_raw("\\\""); break;
            case '\\': write_raw("\\\\"); break;
            case '\n': write_raw("\\n"); break;
            case '\r': write_raw("\\r"); break;
            case '\t': write_raw("\\t"); break;
            case '\b': write_raw("\\b"); break;
            case '\f': write_raw("\\f"); break;
            default:
                if (byte < 0x20) {
                    write_raw("\\u00");
                    write_byte(hex[byte >> 4]);
                    write_byte(hex[byte & 0x0f]);
                } else {
                    write_byte(ch);
                }
        }
    }
    write_byte('"');
}

void Server::drain() {
    std::size_t offset = 0;
    unsigned int idle = 0;
    while (offset < out_used_ && !write_failed_) {
        const auto pending = std::as_bytes(std::span<const char>{out_.data() + offset,
                                                                 out_used_ - offset});
        std::size_t written = 0;
        if (console_.write(pending, written) != mm::stdio::Status::Ok ||
            written > pending.size()) {
            write_failed_ = true;
            break;
        }
        if (written == 0) {
            if (++idle == write_attempts) write_failed_ = true;
            continue;
        }
        idle = 0;
        offset += written;
    }
    out_used_ = 0;
}

}  // namespace mm::mcp
