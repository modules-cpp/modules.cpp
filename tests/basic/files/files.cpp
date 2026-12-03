// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// A small in-memory volume for exercising basic.files. It keeps the rules
// mm.fs's Volume documents the way a real driver would: open for writing
// forbids a second open; read-only volumes refuse writes. That is what makes
// the line discipline and access honesties observable.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import mm.fs;
import mm.test;
import basic;
import basic.files;

namespace {

inline bool ok(const basic::Status& s) { return s.ok(); }

using mm::fs::Access;
using mm::fs::Disposition;
using mm::fs::Handle;
using mm::fs::Kind;
using mm::fs::Stat;
using mm::fs::Status;
using mm::test::expect;

class MemoryVolume final : public mm::fs::Volume {
public:
    MemoryVolume() { reset(); }

    void reset() {
        // path -> data (volume-relative, no leading slash)
        files_.clear();
        next_handle_ = 0;
        slots_.clear();
        read_only = false;
        fail_tell = false;
        fail_stat = false;
    }

    bool read_only = false;
    bool fail_tell = false;
    bool fail_stat = false;

    Status open(std::string_view path, Access access, Disposition disposition,
                Handle& handle) override {
        const std::string key{path};
        const auto is_write = access != Access::Read;
        if (read_only && is_write) return Status::ReadOnly;
        auto found = files_.find(key);
        if (found == files_.end()) {
            if (disposition == Disposition::OpenExisting) return Status::NotFound;
            files_.emplace(key, std::vector<std::byte>{});
            found = files_.find(key);
        } else if (disposition == Disposition::CreateNew) {
            return Status::Exists;
        }
        // a file open for writing cannot be opened again
        for (const auto& slot : slots_) {
            if (slot.used && slot.path == key && slot.is_write) return Status::Busy;
        }
        const auto slot = next_handle_++;
        slots_.push_back({key, is_write, 0, true});
        handle = static_cast<Handle>(slot);
        return Status::Ok;
    }

    Status read(Handle handle, std::span<std::byte> into, std::size_t& count) override {
        auto& entry = slot(handle);
        const auto& data = files_[entry.path];
        const auto available = entry.offset < data.size() ? data.size() - entry.offset : 0;
        const auto taken = static_cast<std::size_t>(
            std::min<std::uint64_t>(available, into.size()));
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(entry.offset), taken, into.begin());
        entry.offset += taken;
        count = taken;
        return Status::Ok;
    }

    Status write(Handle handle, std::span<const std::byte> from, std::size_t& count) override {
        auto& entry = slot(handle);
        if (!entry.is_write) return Status::BadArgument;
        auto& data = files_[entry.path];
        const auto at = entry.offset < data.size() ? entry.offset : data.size();
        for (std::size_t i = 0; i < from.size(); ++i) {
            if (at + i >= data.size()) {
                data.push_back(from[i]);
            } else {
                data[at + i] = from[i];
            }
        }
        entry.offset = at + from.size();
        count = from.size();
        return Status::Ok;
    }

    Status stat(std::string_view path, Stat& stat) override {
        if (fail_stat) return Status::TransportError;
        const auto found = files_.find(std::string{path});
        if (found == files_.end()) return Status::NotFound;
        stat = {Kind::File, static_cast<std::uint64_t>(found->second.size()), 0, false};
        return Status::Ok;
    }

    Status remove(std::string_view path) override {
        const std::string key{path};
        // a file open elsewhere (in this volume) blocks removal
        for (const auto& slot : slots_) {
            if (slot.used && slot.path == key) return Status::Busy;
        }
        if (files_.erase(key) == 0) return Status::NotFound;
        return Status::Ok;
    }

    Status close(Handle handle) override {
        const auto index = handle;
        if (index >= slots_.size() || !slots_[index].used) return Status::BadArgument;
        slots_[index].used = false;
        return Status::Ok;
    }

    Status tell(Handle handle, std::uint64_t& offset) override {
        if (fail_tell) return Status::TransportError;
        const auto index = handle;
        if (index >= slots_.size() || !slots_[index].used) return Status::BadArgument;
        offset = slots_[index].offset;
        return Status::Ok;
    }

    Status seek(Handle handle, std::uint64_t offset) override {
        const auto index = handle;
        if (index >= slots_.size() || !slots_[index].used) return Status::BadArgument;
        slots_[index].offset = offset;
        return Status::Ok;
    }

    Status flush() override { return Status::Ok; }

private:
    struct Slot {
        std::string path;
        bool is_write;
        std::uint64_t offset;
        bool used;
    };

    Slot& slot(Handle handle) {
        if (handle >= slots_.size() || !slots_[handle].used) {
            // an unread slot is BadArgument, not a crash
            static Slot bad{"", false, 0, false};
            return bad;
        }
        return slots_[handle];
    }

    std::map<std::string, std::vector<std::byte>> files_;
    std::vector<Slot> slots_;
    std::uint64_t next_handle_ = 0;
};

MemoryVolume volume;

struct Register {
    Register() { static_cast<void>(mm::fs::mount("/", volume)); }
};
const Register registered;

void reset() {
    volume.reset();
    // the mount table is shared across cases; leave it registered
}

// ---------------------------------------------------------------------------
// constants
// ---------------------------------------------------------------------------

void constants_are_pinned() {
    expect(basic::files::max_path_length == 255, "max path is 255");
    expect(basic::files::max_line_length == 1024, "max line is 1024");
    expect(basic::files::max_open == 8, "max open is 8");
    static_assert(basic::files::max_path_length == 255);
    static_assert(basic::files::max_line_length == 1024);
}

// ---------------------------------------------------------------------------
// open/create/exists/remove
// ---------------------------------------------------------------------------

void open_and_exists() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/hello.txt", file)), "a create succeeds");
    expect(file.is_open(), "the file is open");
    expect(basic::files::exists("/hello.txt"), "the path exists");
    expect(!basic::files::exists("/missing.txt"), "a missing path does not exist");
    static_cast<void>(file.close());
}

void open_existing_is_not_created() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/world.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    basic::File reopened;
    expect(ok(basic::files::open("/world.txt", reopened)), "an open succeeds");
    expect(reopened.is_open(), "the file is open");
    static_cast<void>(reopened.close());
}

void create_existing_is_refused() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/once.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    basic::File again;
    expect(!ok(basic::files::create("/once.txt", again)), "a second create is refused");
}

void remove_works_and_reports_missing() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/gone.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    expect(ok(basic::files::remove("/gone.txt")), "a remove succeeds");
    expect(!basic::files::exists("/gone.txt"), "the path is gone");
    expect(!ok(basic::files::remove("/gone.txt")), "removing a missing path fails");
}

void invalid_paths_are_refused() {
    reset();
    basic::File file;
    expect(!ok(basic::files::open("", file)), "an empty path is refused");
    basic::String long_path;
    for (int i = 0; i < 300; ++i) {
        static_cast<void>(long_path.append('a'));
    }
    expect(basic::files::open(long_path, file).code() == basic::StatusCode::invalid_argument,
           "an over-length path is invalid_argument");
    expect(basic::files::open("a\0b", file).code() == basic::StatusCode::invalid_argument,
           "a path with a zero code unit is invalid_argument");
    expect(!basic::files::exists(""), "exists is false for an empty path");
    expect(!basic::files::exists("a\0b"), "exists is false for a zero-containing path");
}

void an_open_handle_is_busy_and_unchanged() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/first.txt", file)), "a create succeeds");
    expect(basic::files::create("/second.txt", file).code() == basic::StatusCode::busy,
           "create on an open handle is busy");
    expect(basic::files::open("/first.txt", file).code() == basic::StatusCode::busy,
           "open on an open handle is busy");
    expect(!basic::files::exists("/second.txt"), "the refused create made nothing");
    expect(ok(file.write_line("still first")), "the handle still refers to the first file");
    static_cast<void>(file.close());
}

void write_line_refuses_a_boundary_in_the_text() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/bounds.txt", file)), "a create succeeds");
    expect(file.write_line("a\nb").code() == basic::StatusCode::invalid_argument,
           "text containing a newline is invalid_argument");
    expect(file.write_line("a\r").code() == basic::StatusCode::invalid_argument,
           "text ending in a carriage return is invalid_argument");
    expect(ok(file.write_line("a\rb")), "a carriage return elsewhere is written");
    static_cast<void>(file.close());
    basic::File closed;
    expect(closed.write_line("a\n").code() == basic::StatusCode::invalid_argument,
           "a closed handle is reported first");
}

// ---------------------------------------------------------------------------
// write_byte/read_byte
// ---------------------------------------------------------------------------

void write_then_read_back() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/bytes.txt", file)), "a create succeeds");
    expect(ok(file.write_byte('x')), "a byte writes");
    expect(ok(file.write_byte('y')), "another byte writes");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/bytes.txt", reopened)), "the file reopens");
    basic::byte a = 0, b = 0;
    expect(ok(reopened.read_byte(a)) && a == static_cast<basic::byte>('x'), "the first byte reads");
    expect(ok(reopened.read_byte(b)) && b == static_cast<basic::byte>('y'), "the second byte reads");
    static_cast<void>(reopened.close());
}

// ---------------------------------------------------------------------------
// line discipline
// ---------------------------------------------------------------------------

void write_line_adds_newline() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/line.txt", file)), "a create succeeds");
    basic::String text("hello");
    expect(ok(file.write_line(text)), "a line writes");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/line.txt", reopened)), "the file reopens");
    basic::String read_back;
    expect(ok(reopened.read_line(read_back)), "the line reads");
    expect(read_back.length() == 5 && std::string_view(basic::detail::data(read_back), read_back.length()) == "hello",
           "the line is exact");
    static_cast<void>(reopened.close());
}

void read_line_refuses_an_over_length_line() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/long.txt", file)), "a create succeeds");
    for (int i = 0; i < 1100; ++i) {
        expect(ok(file.write_byte('x')), "a byte writes");
    }
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/long.txt", reopened)), "the file reopens");
    basic::String line;
    expect(!ok(reopened.read_line(line)), "an over-length line is refused");
    static_cast<void>(reopened.close());
}

void read_line_reads_until_newline() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/lines.txt", file)), "a create succeeds");
    basic::String first("one");
    basic::String second("two");
    expect(ok(file.write_line(first)), "the first line writes");
    expect(ok(file.write_line(second)), "the second line writes");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/lines.txt", reopened)), "the file reopens");
    basic::String line;
    expect(ok(reopened.read_line(line)), "the first line reads");
    expect(line.length() == 3 && std::string_view(basic::detail::data(line), line.length()) == "one",
           "the first line is exact");
    expect(ok(reopened.read_line(line)), "the second line reads");
    expect(line.length() == 3 && std::string_view(basic::detail::data(line), line.length()) == "two",
           "the second line is exact");
    // end of file: no more lines, and the argument is left unchanged
    const auto third = reopened.read_line(line);
    expect(third.code() == basic::StatusCode::end_of_input, "no third line");
    expect(std::string_view(basic::detail::data(line), line.length()) == "two",
           "a failed read_line leaves its argument unchanged");
    static_cast<void>(reopened.close());
}

void read_line_handles_a_partial_final_line() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/partial.txt", file)), "a create succeeds");
    // write the raw bytes without a trailing newline via write_byte
    expect(ok(file.write_byte('a')), "the first byte writes");
    expect(ok(file.write_byte('b')), "the second byte writes");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/partial.txt", reopened)), "the file reopens");
    basic::String line;
    expect(ok(reopened.read_line(line)), "the partial line reads");
    expect(line.length() == 2 && std::string_view(basic::detail::data(line), line.length()) == "ab",
           "the partial line is exact");
    static_cast<void>(reopened.close());
}

void read_line_removes_a_carriage_return_before_newline() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/crlf.txt", file)), "a create succeeds");
    expect(ok(file.write_byte('a')), "the byte writes");
    expect(ok(file.write_byte('\r')), "the carriage return writes");
    expect(ok(file.write_byte('\n')), "the newline writes");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/crlf.txt", reopened)), "the file reopens");
    basic::String line;
    expect(ok(reopened.read_line(line)), "the line reads");
    expect(std::string_view(basic::detail::data(line), line.length()) == "a",
           "the \\r before the newline is removed");
    static_cast<void>(reopened.close());
}

// ---------------------------------------------------------------------------
// access honesty
// ---------------------------------------------------------------------------

void read_only_volume_refuses_write() {
    reset();
    volume.read_only = true;
    basic::File file;
    expect(!ok(basic::files::create("/ro.txt", file)), "a create on a read-only volume fails");
    volume.read_only = false;
}

void read_only_volume_reports_the_ordered_codes() {
    // Spec 22.3: existence and absence are decided before the read-only
    // refusal (steps 6 and 7).
    reset();
    basic::File file;
    expect(ok(basic::files::create("/seen.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    volume.read_only = true;
    basic::File probe;
    expect(basic::files::create("/seen.txt", probe).code() == basic::StatusCode::already_exists,
           "create on a visible existing file is already_exists");
    expect(basic::files::open("/absent.txt", probe).code() == basic::StatusCode::not_found,
           "open on a missing file is not_found");
    expect(basic::files::open("/seen.txt", probe).code() == basic::StatusCode::permission,
           "open for writing on a read-only volume is permission");
    expect(basic::files::create("/new.txt", probe).code() == basic::StatusCode::permission,
           "create of a new file on a read-only volume is permission");
    volume.read_only = false;
}

void remove_stops_on_a_failed_lookup() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/keep.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    volume.fail_stat = true;
    expect(basic::files::remove("/keep.txt").code() == basic::StatusCode::io_error,
           "a failed lookup is reported");
    volume.fail_stat = false;
    expect(basic::files::exists("/keep.txt"), "the file was not removed");
}

void double_open_of_an_open_file_is_refused() {
    reset();
    basic::File first;
    expect(ok(basic::files::create("/busy.txt", first)), "a create succeeds");
    basic::File second;
    expect(!ok(basic::files::open("/busy.txt", second)), "a second open of an open file fails");
    static_cast<void>(first.close());
}

// ---------------------------------------------------------------------------
// spec 25.4 — an overlong line is restored to its start
// ---------------------------------------------------------------------------

void overlong_line_restores_the_file_position() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/overlong.txt", file)), "a create succeeds");
    // Bytes must be distinct and never '\n': an '\n' inside the line would
    // terminate it early, which proves nothing about the rollback.
    // byte i = (i % 223) + 32 gives distinct printable bytes.
    for (int i = 0; i < 1030; ++i) {
        expect(ok(file.write_byte(static_cast<basic::byte>((i % 223) + 32))), "a byte writes");
    }
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/overlong.txt", reopened)), "the file reopens");
    basic::String line;
    expect(!ok(reopened.read_line(line)), "an over-length line is refused");
    // the position is restored to the start of the line: a later read
    // re-reads the same line's start, not the byte after it.  The first
    // byte of the line is 32; a rolled position would read a different one.
    basic::byte first = 0;
    expect(ok(reopened.read_byte(first)), "a later read_byte succeeds");
    expect(first == static_cast<basic::byte>(32),
           "the byte after the refusal is the line's start");
    static_cast<void>(reopened.close());
}

void read_line_overlong_after_a_failed_tell_reports_the_honest_failure() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/overlong-tell.txt", file)), "a create succeeds");
    for (int i = 0; i < 1030; ++i) {
        expect(ok(file.write_byte(static_cast<basic::byte>((i % 223) + 32))), "a byte writes");
    }
    static_cast<void>(file.close());

    volume.fail_tell = true;  // the volume cannot report the position
    basic::File reopened;
    expect(ok(basic::files::open("/overlong-tell.txt", reopened)), "the file reopens");
    basic::String line;
    const auto status = reopened.read_line(line);
    expect(!ok(status), "an overlong line is refused");
    expect(status.code() == basic::StatusCode::io_error,
           "the honest tell failure is reported, not a blanket unsupported");
    volume.fail_tell = false;  // tidy: the volume must not stay dead
    static_cast<void>(reopened.close());
}

void read_line_on_an_empty_file_reports_end_of_input() {
    reset();
    basic::File file;
    expect(ok(basic::files::create("/empty.txt", file)), "a create succeeds");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/empty.txt", reopened)), "the file reopens");
    basic::String line;
    expect(!ok(reopened.read_line(line)), "an empty file reports end of input");
    expect(reopened.read_line(line).code() == basic::StatusCode::end_of_input,
           "the failure is end_of_input");
    static_cast<void>(reopened.close());
}

void write_line_at_the_exact_limit_succeeds() {
    // The pinned limit is 1024 and basic::String is a 1024-byte string: a
    // line at the exact limit writes and reads back exactly.
    reset();
    basic::File file;
    expect(ok(basic::files::create("/wide.txt", file)), "a create succeeds");
    basic::String text;
    for (int i = 0; i < basic::files::max_line_length; ++i) {
        expect(text.append('y').ok(), "the string fills to its limit");
    }
    expect(ok(file.write_line(text)), "a line at the limit writes");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/wide.txt", reopened)), "the file reopens");
    basic::String line;
    expect(ok(reopened.read_line(line)), "the line reads back");
    expect(line.length() == basic::files::max_line_length,
           "the line is exact at the limit");
    static_cast<void>(reopened.close());
}

void a_full_length_crlf_line_reads() {
    // A line at the exact limit, ended by \r\n: the \r is held until the
    // \n decides it, so the line is not refused for the \r.
    reset();
    basic::File file;
    expect(ok(basic::files::create("/wide-crlf.txt", file)), "a create succeeds");
    for (int i = 0; i < basic::files::max_line_length; ++i) {
        expect(ok(file.write_byte('z')), "a byte writes");
    }
    expect(ok(file.write_byte('\r')), "the carriage return writes");
    expect(ok(file.write_byte('\n')), "the newline writes");
    static_cast<void>(file.close());

    basic::File reopened;
    expect(ok(basic::files::open("/wide-crlf.txt", reopened)), "the file reopens");
    basic::String line;
    expect(ok(reopened.read_line(line)), "the full-length CRLF line reads");
    expect(line.length() == basic::files::max_line_length, "the \\r is removed");
    static_cast<void>(reopened.close());
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"a read-only volume reports the ordered codes", &read_only_volume_reports_the_ordered_codes},
    {"remove stops on a failed lookup", &remove_stops_on_a_failed_lookup},
    {"a full-length CRLF line reads", &a_full_length_crlf_line_reads},
    {"open and exists", &open_and_exists},
    {"open existing is not recreated", &open_existing_is_not_created},
    {"create on an existing path is refused", &create_existing_is_refused},
    {"remove works and reports missing", &remove_works_and_reports_missing},
    {"invalid paths are refused", &invalid_paths_are_refused},
    {"an open handle is busy and unchanged", &an_open_handle_is_busy_and_unchanged},
    {"write_line refuses a boundary in the text", &write_line_refuses_a_boundary_in_the_text},
    {"write then read back", &write_then_read_back},
    {"write_line adds a newline", &write_line_adds_newline},
    {"read_line refuses an over-length line", &read_line_refuses_an_over_length_line},
    {"read_line reads until newline", &read_line_reads_until_newline},
    {"read_line handles a partial final line", &read_line_handles_a_partial_final_line},
    {"read_line removes a \\r before the newline", &read_line_removes_a_carriage_return_before_newline},
    {"read-only volume refuses a write", &read_only_volume_refuses_write},
    {"a double open is refused", &double_open_of_an_open_file_is_refused},
    {"an overlong line restores the position", &overlong_line_restores_the_file_position},
    {"an overlong line after a failed tell reports the honest failure", &read_line_overlong_after_a_failed_tell_reports_the_honest_failure},
    {"an empty file reports end of input", &read_line_on_an_empty_file_reports_end_of_input},
    {"a line at the exact limit writes", &write_line_at_the_exact_limit_succeeds},
};

const mm::test::registrar reg{"basic.files", cases};

}  // namespace
