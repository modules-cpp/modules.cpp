// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <array>
#include <charconv>
#include <cstddef>
#include <string_view>

import mm.mcp;
import mm.stdio;

namespace {

mm::mcp::ToolResult echo(const mm::mcp::Arguments& arguments, void*) {
    static std::array<char, 256> text{};
    std::size_t length = 0;
    if (arguments.string("text", text, length) != mm::mcp::Status::Ok)
        return {"text must be a string of at most 256 bytes", true};
    return {{text.data(), length}, false};
}

mm::mcp::ToolResult add(const mm::mcp::Arguments& arguments, void*) {
    static std::array<char, 24> sum{};
    long long a = 0;
    long long b = 0;
    if (arguments.integer("a", a) != mm::mcp::Status::Ok ||
        arguments.integer("b", b) != mm::mcp::Status::Ok)
        return {"a and b must be integers", true};
    const auto result = std::to_chars(sum.data(), sum.data() + sum.size(), a + b);
    return {{sum.data(), static_cast<std::size_t>(result.ptr - sum.data())}, false};
}

std::array<mm::mcp::Tool, 2> tools{};
std::array<char, 1024> line{};

}  // namespace

int main() {
    auto& console = mm::stdio::selected_console();
    // An unserved host has no console to serve on, which is not a failure.
    const auto initialized = console.initialize();
    if (initialized == mm::stdio::Status::Unsupported) return 0;
    if (initialized != mm::stdio::Status::Ok) return 1;
    mm::mcp::Server server{tools, line, console};
    server.set_identity({.name = "mcp-smoke", .version = "0.1.0"});
    (void)server.add_tool({
        .name = "echo",
        .description = "Return the text argument unchanged.",
        .input_schema = R"({"type":"object","properties":{"text":{"type":"string"}},)"
                        R"("required":["text"]})",
        .handler = &echo});
    (void)server.add_tool({
        .name = "add",
        .description = "Add two integers.",
        .input_schema = R"({"type":"object","properties":{"a":{"type":"integer"},)"
                        R"("b":{"type":"integer"}},"required":["a","b"]})",
        .handler = &add});
    return server.run() == mm::mcp::Status::Ok ? 0 : 2;
}
