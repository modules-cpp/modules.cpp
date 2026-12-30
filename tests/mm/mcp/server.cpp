// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

import mm.mcp;
import mm.stdio;
import mm.test;

namespace {

using mm::mcp::Status;
using mm::test::expect;

// A console that serves input in reads of at most chunk bytes, then ends,
// and records every byte written.
class MemoryConsole : public mm::stdio::Console {
public:
    [[nodiscard]] mm::stdio::Status write(std::span<const std::byte> bytes,
                                          std::size_t& written) override {
        output.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        written = bytes.size();
        return mm::stdio::Status::Ok;
    }
    [[nodiscard]] mm::stdio::Status read(std::span<std::byte> into,
                                         std::size_t& count) override {
        if (into.empty()) {
            count = 0;
            return mm::stdio::Status::Ok;
        }
        if (position == input.size()) return mm::stdio::Status::EndOfInput;
        const auto take = std::min({into.size(), chunk, input.size() - position});
        for (std::size_t i = 0; i < take; ++i)
            into[i] = static_cast<std::byte>(input[position + i]);
        position += take;
        count = take;
        return mm::stdio::Status::Ok;
    }
    [[nodiscard]] mm::stdio::Status flush() override { return mm::stdio::Status::Ok; }

    std::string input;
    std::size_t position = 0;
    std::size_t chunk = 7;
    std::string output;
};

mm::mcp::ToolResult echo(const mm::mcp::Arguments& arguments, void*) {
    static std::array<char, 64> text{};
    std::size_t length = 0;
    if (arguments.string("text", text, length) != Status::Ok)
        return {"text is required", true};
    return {{text.data(), length}, false};
}

mm::mcp::ToolResult add(const mm::mcp::Arguments& arguments, void* context) {
    auto& calls = *static_cast<int*>(context);
    ++calls;
    double a = 0;
    double b = 0;
    if (arguments.number("a", a) != Status::Ok || arguments.number("b", b) != Status::Ok)
        return {"a and b must be numbers", true};
    return {a + b == 4.5 ? "4.5" : "other", false};
}

struct Fixture {
    MemoryConsole console;
    std::array<mm::mcp::Tool, 2> tools{};
    std::array<char, 256> line{};
    mm::mcp::Server server{tools, line, console};
    int calls = 0;

    Fixture() {
        (void)server.add_tool({.name = "echo",
                               .description = "Echo text",
                               .input_schema =
                                   R"({"type":"object","properties":{"text":{"type":"string"}}})",
                               .handler = &echo});
        (void)server.add_tool({.name = "add", .handler = &add, .context = &calls});
    }

    std::string answer(std::string_view message) {
        console.output.clear();
        expect(server.handle(message) == Status::Ok, "a reply is written");
        return console.output;
    }
};

void initialize_negotiates_the_revision() {
    Fixture f;
    f.server.set_identity({.name = "pico", .version = "1.0", .instructions = "Say hi"});
    expect(f.answer(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":)"
                    R"({"protocolVersion":"2025-03-26","capabilities":{}}})") ==
               R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2025-03-26",)"
               R"("capabilities":{"tools":{"listChanged":false}},)"
               R"("serverInfo":{"name":"pico","version":"1.0"},"instructions":"Say hi"}})"
               "\n",
           "a supported revision is answered in kind, with identity and instructions");
    expect(f.answer(R"({"jsonrpc":"2.0","id":"a","method":"initialize","params":)"
                    R"({"protocolVersion":"1999-01-01"}})")
                   .find(R"("id":"a","result":{"protocolVersion":"2025-06-18")") !=
               std::string::npos,
           "an unknown revision is answered with the server's own, and a string id echoes");
    expect(!f.server.initialized(), "not initialized before the notification");
    expect(f.answer(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty(),
           "the initialized notification earns no reply");
    expect(f.server.initialized(), "and marks the session initialized");
}

void ping_answers_an_empty_result() {
    Fixture f;
    expect(f.answer(R"({"jsonrpc":"2.0","id":7,"method":"ping"})") ==
               "{\"jsonrpc\":\"2.0\",\"id\":7,\"result\":{}}\n",
           "ping answers {}");
}

void tools_list_describes_every_tool() {
    Fixture f;
    expect(f.answer(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})") ==
               R"({"jsonrpc":"2.0","id":2,"result":{"tools":[)"
               R"({"name":"echo","description":"Echo text","inputSchema":)"
               R"({"type":"object","properties":{"text":{"type":"string"}}}},)"
               R"({"name":"add","inputSchema":{"type":"object"}}]}})"
               "\n",
           "names, descriptions when given, and schemas, defaulted when empty");
}

void tools_call_decodes_arguments_and_escapes_the_result() {
    Fixture f;
    expect(f.answer(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":)"
                    R"({"name":"echo","arguments":{"text":"a\"b\nc\u0001\u00e9"}}})") ==
               R"({"jsonrpc":"2.0","id":3,"result":{"content":[{"type":"text",)"
               R"("text":"a\"b\nc\u0001)"
               "\xc3\xa9"
               R"("}],"isError":false}})"
               "\n",
           "escapes decode on the way in and control characters escape on the way out");
    expect(f.answer(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":)"
                    R"({"name":"add","arguments":{"a":1.25,"b":3.25}}})")
                   .find(R"("text":"4.5"}],"isError":false)") != std::string::npos &&
               f.calls == 1,
           "fractional numbers reach the handler, with its context");
    expect(f.answer(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"echo"}})")
                   .find(R"("text":"text is required"}],"isError":true)") != std::string::npos,
           "missing arguments are an empty object, and a tool failure is isError");
}

void protocol_faults_are_json_rpc_errors() {
    Fixture f;
    expect(f.answer("{not json") ==
               "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,"
               "\"message\":\"Parse error\"}}\n",
           "unparsable input is a parse error with a null id");
    expect(f.answer(R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])").find("-32600") !=
               std::string::npos,
           "a batch is an invalid request");
    expect(f.answer(R"({"jsonrpc":"1.0","id":1,"method":"ping"})").find(R"("id":1,"error":{"code":-32600)") !=
               std::string::npos,
           "the wrong jsonrpc version is an invalid request that keeps its id");
    expect(f.answer(R"({"jsonrpc":"2.0","id":null,"method":"ping"})").find("-32600") !=
               std::string::npos,
           "a null id is an invalid request");
    expect(f.answer(R"({"jsonrpc":"2.0","id":1,"method":"resources/list"})").find("-32601") !=
               std::string::npos,
           "an unknown method is method not found");
    expect(f.answer(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"nope"}})")
                   .find(R"("code":-32602,"message":"Unknown tool")") != std::string::npos,
           "an unknown tool is invalid params");
    expect(f.answer(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":)"
                    R"({"name":"echo","arguments":[1]}})")
                   .find("-32602") != std::string::npos,
           "arguments that are not an object are invalid params");
    expect(f.answer(R"({"jsonrpc":"2.0","method":"no/such"})").empty(),
           "an unknown notification earns nothing");
    expect(f.answer(R"({"jsonrpc":"2.0","id":9,"result":{}})").empty(),
           "a response earns nothing");
    expect(f.answer("   ").empty(), "a blank line earns nothing");
}

void poll_frames_lines_across_reads() {
    Fixture f;
    f.console.input = std::string{R"({"jsonrpc":"2.0","id":1,"method":"ping"})"} + "\r\n" +
                      std::string(300, 'x') + "\n" +
                      R"({"jsonrpc":"2.0","id":2,"method":"ping"})";
    expect(f.server.run() == Status::Ok, "run answers Ok when the input ends");
    expect(f.console.output ==
               "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\n"
               "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32600,"
               "\"message\":\"Request too large\"}}\n"
               "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}\n",
           "CRLF, an oversized line, and a last line without a newline are each answered");
    expect(f.server.poll() == Status::EndOfInput, "poll reports the end");
}

void registration_is_checked() {
    MemoryConsole console;
    std::array<mm::mcp::Tool, 1> tools{};
    std::array<char, 16> line{};
    mm::mcp::Server server{tools, line, console};
    expect(server.add_tool({.name = "", .handler = &echo}) == Status::BadArgument,
           "a nameless tool is refused");
    expect(server.add_tool({.name = "x"}) == Status::BadArgument,
           "a tool without a handler is refused");
    expect(server.add_tool({.name = "x", .input_schema = "[1]", .handler = &echo}) ==
               Status::BadArgument,
           "a schema that is not an object is refused");
    expect(server.add_tool({.name = "x", .handler = &echo}) == Status::Ok, "a tool registers");
    expect(server.add_tool({.name = "x", .handler = &echo}) == Status::Duplicate,
           "a repeated name is refused");
    expect(server.add_tool({.name = "y", .handler = &echo}) == Status::TooMany,
           "a full table is reported");
    expect(server.tool_count() == 1, "one tool is registered");
}

void arguments_report_what_they_find() {
    const mm::mcp::Arguments arguments{
        R"({"s":"hello","n":12,"f":-0.5,"t":true,"o":{"s":"inner"},"big":123456789012345678901})"};
    std::array<char, 4> small{};
    std::size_t length = 0;
    expect(arguments.string("s", small, length) == Status::Overflow && length == 5,
           "a short buffer is Overflow with the length needed");
    std::array<char, 8> enough{};
    expect(arguments.string("s", enough, length) == Status::Ok &&
               std::string_view(enough.data(), length) == "hello",
           "a string decodes");
    long long integer = 0;
    expect(arguments.integer("n", integer) == Status::Ok && integer == 12, "an integer reads");
    expect(arguments.integer("f", integer) == Status::WrongType, "a fraction is not an integer");
    expect(arguments.integer("big", integer) == Status::Overflow, "beyond long long overflows");
    double number = 0;
    expect(arguments.number("f", number) == Status::Ok && number == -0.5, "a number reads");
    bool flag = false;
    expect(arguments.boolean("t", flag) == Status::Ok && flag, "a boolean reads");
    expect(arguments.string("n", enough, length) == Status::WrongType, "types are checked");
    expect(arguments.integer("missing", integer) == Status::NotFound, "absence is reported");
    expect(arguments.has("o") && !arguments.has("inner"),
           "only top-level members are found, past a nested object");
    expect(mm::mcp::Arguments{}.json() == "{}", "default arguments are an empty object");
    mm::mcp::Arguments inner;
    expect(arguments.object("o", inner) == Status::Ok && inner.json() == R"({"s":"inner"})" &&
               inner.string("s", enough, length) == Status::Ok &&
               std::string_view(enough.data(), length) == "inner",
           "a nested object reads as Arguments over exactly its bytes");
    expect(arguments.object("s", inner) == Status::WrongType, "a string is not an object");
    expect(arguments.object("none", inner) == Status::NotFound, "nor is a missing member");
}

const mm::test::case_ cases[] = {
    {"initialize negotiates the revision", &initialize_negotiates_the_revision},
    {"ping answers an empty result", &ping_answers_an_empty_result},
    {"tools/list describes every tool", &tools_list_describes_every_tool},
    {"tools/call decodes and escapes", &tools_call_decodes_arguments_and_escapes_the_result},
    {"protocol faults are JSON-RPC errors", &protocol_faults_are_json_rpc_errors},
    {"poll frames lines across reads", &poll_frames_lines_across_reads},
    {"registration is checked", &registration_is_checked},
    {"arguments report what they find", &arguments_report_what_they_find},
};

const mm::test::registrar reg{"mm.mcp", cases};

}  // namespace
