// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <cstdlib>
#include <cstring>

namespace {

[[nodiscard]] bool parse_status(const char* text, int& value) {
    value = 0;
    if (text == nullptr || *text == '\0') return false;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') return false;
        value = value * 10 + (*p - '0');
        if (value > 255) return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    int status = 0;
    if (argc != 3 || !parse_status(argv[2], status)) return 99;
    if (std::strcmp(argv[1], "exit") == 0) std::_Exit(status);
    if (std::strcmp(argv[1], "return") == 0) return status;
    return 99;
}
