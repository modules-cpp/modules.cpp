// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <unistd.h>

module mm.shell.posix;

import :environment;

// POSIX leaves environ for the program to declare. glibc's unistd.h declares
// it under _GNU_SOURCE; macOS's does not. C language linkage keeps this the
// same entity as a header's declaration, as with popen in mm.build.
extern "C" char** environ;

namespace mm::shell {

std::filesystem::path current_shell() {
    const char* value = std::getenv("SHELL");
    if (value == nullptr) return {};
    return std::filesystem::path(value);
}

std::optional<std::string> get(std::string_view name) {
    const std::string key(name);
    const char* value = std::getenv(key.c_str());
    if (value == nullptr) return std::nullopt;
    return std::string(value);
}

bool set(std::string_view name, std::string_view value, bool overwrite) {
    const std::string key(name);
    const std::string val(value);
    return ::setenv(key.c_str(), val.c_str(), overwrite ? 1 : 0) == 0;
}

bool unset(std::string_view name) {
    const std::string key(name);
    return ::unsetenv(key.c_str()) == 0;
}

std::vector<std::string> snapshot_environment() {
    std::vector<std::string> entries;
    for (char** entry = ::environ; entry != nullptr && *entry != nullptr;
         ++entry) {
        entries.emplace_back(*entry);
    }
    return entries;
}

std::uint32_t process_id() {
    return static_cast<std::uint32_t>(::getpid());
}

}  // namespace mm::shell
