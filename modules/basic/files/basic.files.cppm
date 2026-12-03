// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <string_view>

export module basic.files;

import basic;
import mm.fs;
import basic.config;

// The `basic.files` module — a line-discipline file resource over mm.fs.
//
// The bodies live in src/files.cpp: this file is the interface, the
// implementation is the implementation. The resource wraps mm.fs's File; the
// line discipline (a `\n` boundary, max path/line length) is basic.files'
// own layer — that is the whole reason this module exists. mm.fs keeps the
// mount slot and accounting: a File open twice, or a remove of an open file,
// is Busy there too.

export namespace basic {
class File;  // forward declared so basic::files can name the parameter type
}

// Declared before File so the friend declarations below can name the functions.
export namespace basic::files {
basic::Status open(const basic::String& path, basic::File& out);
basic::Status create(const basic::String& path, basic::File& out);
}

export namespace basic {

// Spec 22.1: a basic::File is a resource. It is default-constructible, cannot
// be copied, moved, or assigned (spec 13.2), and its destructor closes an
// open handle.
class File {
public:
    File() = default;
    File(File&&) = delete;
    File& operator=(File&&) = delete;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File();

    // Whether the resource is open (an open mm.fs File).
    [[nodiscard]] bool is_open() const;

    // Reads one line without the newline. A partial final line still
    // succeeds (success with what was read). A line past max_line_length
    // fails with capacity, and the file position is restored to the start of
    // the line so a later read can re-read it — the rollback is reported
    // honestly: a tell or seek failure surfaces as its status, and a volume
    // that cannot report a position cannot honor the rollback, so the
    // overlong path reports the tell's actual status (e.g. io_error), not a
    // blanket unsupported. EOF before any bytes reports
    // end_of_input.
    [[nodiscard]] basic::Status read_line(basic::String& out);

    // Writes text plus the `\n` boundary (spec 22.4).  Errors, first match
    // wins: a closed handle is invalid_argument; text containing `\n` or
    // ending in `\r` is invalid_argument; text past max_line_length is
    // capacity.
    [[nodiscard]] basic::Status write_line(const basic::String& text);

    // Reads one byte into c.
    [[nodiscard]] basic::Status read_byte(basic::byte& c);

    // Writes one byte.
    [[nodiscard]] basic::Status write_byte(basic::byte c);

    // Closes the resource (a no-op when it is already closed).
    [[nodiscard]] basic::Status close();

private:
    friend basic::Status basic::files::open(const basic::String& path, basic::File& out);
    friend basic::Status basic::files::create(const basic::String& path, basic::File& out);

    mm::fs::File impl_;
};

}  // namespace basic

export namespace basic::files {

// Spec 22.2: the limits, from the target configuration.
constexpr int max_path_length = basic::config::files_max_path_length;
constexpr int max_line_length = basic::config::files_max_line_length;
constexpr int max_open = basic::config::files_max_open;

// Spec 22.3: open an existing path for reading and writing.
// invalid_argument for an empty, over-long, or zero-containing path; busy when
// the handle is already open or max_open handles are open; not_found for a
// missing file.
[[nodiscard]] basic::Status open(const basic::String& path, basic::File& out);

// Spec 25.3: create a path for reading and writing.
// Fails with already_exists when the path is already present.
[[nodiscard]] basic::Status create(const basic::String& path, basic::File& out);

// Spec 25.3: remove a path. NotFound when it does not exist.
[[nodiscard]] basic::Status remove(const basic::String& path);

// Spec 22.3: whether the module can see the path.  false for a missing path,
// an empty, over-long, or zero-containing path, or a denied path.
[[nodiscard]] bool exists(const basic::String& path);

}  // namespace basic::files
