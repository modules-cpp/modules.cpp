// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <string_view>

export module basic.files;

import basic;
import mm.fs;

// The `basic.files` module — a line-discipline file resource over mm.fs.
//
// The bodies live in src/files.cpp: this file is the interface, the
// implementation is the implementation. The resource wraps mm.fs's File; the
// line discipline (a `\n` boundary, max path/line length) is basic.files' own
// layer — that is the whole reason this module exists. mm.fs keeps the mount
// slot and accounting: a File open twice, or a remove of an open file, is
// Busy there too.

export namespace basic::files {

// Pinned bounds, asserted by tests.
constexpr int files_max_path_length = 255;   // mm.fs's max_path
constexpr int files_max_line_length = 1024;  // pinned

class File {
public:
    File() = default;
    File(File&& other) noexcept = default;
    File& operator=(File&& other) noexcept = default;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() = default;

    // Whether the resource is open (an open mm.fs File).
    [[nodiscard]] bool is_open() const;

    // Reads up to the next `\n` boundary into out. A partial final line still
    // succeeds; a line past files_max_line_length fails with capacity.
    [[nodiscard]] basic::Status read_line(basic::String& out);

    // Writes text plus the `\n` boundary. A text past files_max_line_length
    // fails with capacity.
    [[nodiscard]] basic::Status write_line(const basic::String& text);

    // Reads one byte into c.
    [[nodiscard]] basic::Status read_byte(char& c);

    // Writes one byte.
    [[nodiscard]] basic::Status write_byte(char c);

    // Closes the resource (or a no-op when it is already closed).
    [[nodiscard]] basic::Status close();

private:
    friend basic::Status open(std::string_view path, File& out);
    friend basic::Status create(std::string_view path, File& out);

    mm::fs::File impl_;
};

// Opens path (read and write), wrapping the mm.fs File in a basic File.
// BadArgument for an empty or over-length path; NotFound for a missing file.
[[nodiscard]] basic::Status open(std::string_view path, File& out);

// Creates path (read and write). Exists when the path is already present.
[[nodiscard]] basic::Status create(std::string_view path, File& out);

// Removes path. NotFound when it does not exist.
[[nodiscard]] basic::Status remove(std::string_view path);

// Whether path exists (an Ok stat answers true; every other status answers false).
[[nodiscard]] bool exists(std::string_view path);

}  // namespace basic::files
