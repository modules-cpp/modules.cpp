// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <array>
#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <span>

import mm.stdio;
import basic;
import basic.stdio;

namespace {

int tokens() {
    using namespace basic::stdio;
    while (true) {
        const auto word = read_word(in);
        if (word.ok()) {
            out << "token:" << word.value() << endl;
            continue;
        }
        const auto code = word.status().code();
        if (code == basic::StatusCode::timeout) {
            out << "idle" << endl;
            continue;
        }
        if (code == basic::StatusCode::end_of_input) {
            out << "end" << endl;
            return 0;
        }
        out << "failed:" << word.status() << endl;
        return 1;
    }
}

[[nodiscard]] bool parse_count(const char* text, unsigned long& value) {
    value = 0;
    if (text == nullptr || *text == '\0') return false;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') return false;
        value = value * 10 + static_cast<unsigned long>(*p - '0');
    }
    return true;
}

int flood(unsigned long total) {
    auto& console = mm::stdio::selected_console();
    if (console.initialize() != mm::stdio::Status::Ok) return 2;
    std::array<std::byte, 4096> page{};
    page.fill(std::byte{'x'});
    unsigned long done = 0;
    while (done < total) {
        const auto size = total - done < page.size() ? total - done : page.size();
        std::size_t written = 0;
        const auto status = console.write(std::span{page}.first(size), written);
        if (status == mm::stdio::Status::TransportError) {
            std::size_t again = 0;
            const bool still_lost =
                console.write(std::span{page}.first(1), again) ==
                    mm::stdio::Status::TransportError &&
                console.flush() == mm::stdio::Status::TransportError;
            return still_lost ? 74 : 75;
        }
        if (status != mm::stdio::Status::Ok) return 1;
        if (written != size) return 76;
        done += written;
    }
    return console.flush() == mm::stdio::Status::Ok ? 0 : 74;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "tokens") == 0) return tokens();
    unsigned long total = 0;
    // flood's statuses are what the host checks, and a WASI Preview 2 command
    // reports every nonzero return from main as 1; std::_Exit keeps them.
    if (argc >= 3 && std::strcmp(argv[1], "flood") == 0 && parse_count(argv[2], total))
        std::_Exit(flood(total));
    return 2;
}
