// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

export module mm.mcp:server;

import mm.stdio;
import :status;
import :arguments;

export namespace mm::mcp {

// The protocol revision this server speaks, and the earlier ones it accepts
// from a client and answers in.
inline constexpr std::string_view protocol_version = "2025-06-18";
inline constexpr std::array<std::string_view, 3> protocol_versions = {
    "2025-06-18", "2025-03-26", "2024-11-05"};

// What a tool answers: one text content item, and whether it reports a
// failure of the tool rather than of the protocol. text must stay valid until
// the handler returns to the server, which writes it at once.
struct ToolResult {
    std::string_view text{};
    bool is_error = false;
};

using ToolHandler = ToolResult (*)(const Arguments& arguments, void* context);

// One tool. input_schema is a JSON Schema object written as given; empty
// means {"type":"object"}. Every view must outlive the server.
struct Tool {
    std::string_view name{};
    std::string_view description{};
    std::string_view input_schema{};
    ToolHandler handler = nullptr;
    void* context = nullptr;
};

// What initialize reports about this server. Empty instructions are left out.
struct Identity {
    std::string_view name = "modules.cpp";
    std::string_view version = "0.1.0";
    std::string_view instructions{};
};

// A Model Context Protocol server over one mm.stdio console: newline-
// delimited JSON-RPC 2.0, the stdio transport the protocol defines. It
// answers initialize, ping, tools/list, and tools/call, and ignores
// notifications. Every buffer is the caller's: tools is the tool table and
// line holds one incoming message, so the longest message the server accepts
// is line's size.
class Server {
public:
    Server(std::span<Tool> tools, std::span<char> line, mm::stdio::Console& console);
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    Server(Server&&) = delete;
    Server& operator=(Server&&) = delete;
    ~Server() = default;

    void set_identity(const Identity& identity) { identity_ = identity; }

    // BadArgument for an empty name, a missing handler, or a schema that is
    // not a JSON object; Duplicate for a name already registered; TooMany
    // when the table is full.
    [[nodiscard]] Status add_tool(const Tool& tool);
    [[nodiscard]] std::size_t tool_count() const { return count_; }

    // Whether the client has sent notifications/initialized.
    [[nodiscard]] bool initialized() const { return initialized_; }

    // Answers one message, the bytes of one line without its newline.
    // Protocol faults are answered on the wire; the status is about the
    // console: Ok, or TransportError when the reply could not be written.
    [[nodiscard]] Status handle(std::string_view message);

    // Reads what the console has waiting and answers each complete line.
    // EndOfInput once the input has ended, after answering a final line
    // that had no newline.
    [[nodiscard]] Status poll();

    // Polls until the input ends, answering Ok then, or until the console
    // fails. Between reads it waits on the console when the console can
    // wait, and polls again when it cannot.
    [[nodiscard]] Status run();

private:
    [[nodiscard]] Status poll_once(bool& idle);
    [[nodiscard]] Status take(char ch);
    [[nodiscard]] Status finish_line();

    void reply_begin(std::string_view id_token);
    void write_raw(std::string_view text);
    void write_string(std::string_view text);
    void write_byte(char ch);
    [[nodiscard]] Status reply_end();
    [[nodiscard]] Status reply_error(std::string_view id_token, int code,
                                     std::string_view message);
    void drain();

    [[nodiscard]] Status answer_initialize(std::string_view id, std::string_view params);
    [[nodiscard]] Status answer_tools_list(std::string_view id);
    [[nodiscard]] Status answer_tools_call(std::string_view id, std::string_view params);
    [[nodiscard]] const Tool* find_tool(std::string_view escaped_name) const;

    std::span<Tool> tools_;
    std::size_t count_ = 0;
    std::span<char> line_;
    std::size_t length_ = 0;
    bool discarding_ = false;   // the current line outgrew line_
    mm::stdio::Console& console_;
    Identity identity_{};
    bool initialized_ = false;

    // Replies are gathered here and written in pieces of this size.
    std::array<char, 128> out_{};
    std::size_t out_used_ = 0;
    bool write_failed_ = false;
};

}
