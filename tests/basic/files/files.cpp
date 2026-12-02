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
    }

    bool read_only = false;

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
    expect(basic::files::files_max_path_length == 255, "max path is 255");
    expect(basic::files::files_max_line_length == 1024, "max line is 1024");
    static_assert(basic::files::files_max_path_length == 255);
    static_assert(basic::files::files_max_line_length == 1024);
}

// ---------------------------------------------------------------------------
// open/create/exists/remove
// ---------------------------------------------------------------------------

void open_and_exists() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/hello.txt", file)), "a create succeeds");
    expect(file.is_open(), "the file is open");
    expect(basic::files::exists("/hello.txt"), "the path exists");
    expect(!basic::files::exists("/missing.txt"), "a missing path does not exist");
    static_cast<void>(file.close());
}

void open_existing_is_not_created() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/world.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    basic::files::File reopened;
    expect(ok(basic::files::open("/world.txt", reopened)), "an open succeeds");
    expect(reopened.is_open(), "the file is open");
    static_cast<void>(reopened.close());
}

void create_existing_is_refused() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/once.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    basic::files::File again;
    expect(!ok(basic::files::create("/once.txt", again)), "a second create is refused");
}

void remove_works_and_reports_missing() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/gone.txt", file)), "a create succeeds");
    static_cast<void>(file.close());
    expect(ok(basic::files::remove("/gone.txt")), "a remove succeeds");
    expect(!basic::files::exists("/gone.txt"), "the path is gone");
    expect(!ok(basic::files::remove("/gone.txt")), "removing a missing path fails");
}

void invalid_paths_are_refused() {
    reset();
    basic::files::File file;
    expect(!ok(basic::files::open("", file)), "an empty path is refused");
    std::string long_path(300, 'a');
    expect(!ok(basic::files::open(long_path, file)), "an over-length path is refused");
}

// ---------------------------------------------------------------------------
// write_byte/read_byte
// ---------------------------------------------------------------------------

void write_then_read_back() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/bytes.txt", file)), "a create succeeds");
    expect(ok(file.write_byte('x')), "a byte writes");
    expect(ok(file.write_byte('y')), "another byte writes");
    static_cast<void>(file.close());

    basic::files::File reopened;
    expect(ok(basic::files::open("/bytes.txt", reopened)), "the file reopens");
    char a = '\0', b = '\0';
    expect(ok(reopened.read_byte(a)) && a == 'x', "the first byte reads");
    expect(ok(reopened.read_byte(b)) && b == 'y', "the second byte reads");
    static_cast<void>(reopened.close());
}

// ---------------------------------------------------------------------------
// line discipline
// ---------------------------------------------------------------------------

void write_line_adds_newline() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/line.txt", file)), "a create succeeds");
    basic::String text("hello");
    expect(ok(file.write_line(text)), "a line writes");
    static_cast<void>(file.close());

    basic::files::File reopened;
    expect(ok(basic::files::open("/line.txt", reopened)), "the file reopens");
    basic::String read_back;
    expect(ok(reopened.read_line(read_back)), "the line reads");
    expect(read_back.length() == 5 && std::string_view(read_back.data(), read_back.length()) == "hello",
           "the line is exact");
    static_cast<void>(reopened.close());
}

void read_line_refuses_an_over_length_line() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/long.txt", file)), "a create succeeds");
    for (int i = 0; i < 1100; ++i) {
        expect(ok(file.write_byte('x')), "a byte writes");
    }
    static_cast<void>(file.close());

    basic::files::File reopened;
    expect(ok(basic::files::open("/long.txt", reopened)), "the file reopens");
    basic::String line;
    expect(!ok(reopened.read_line(line)), "an over-length line is refused");
    static_cast<void>(reopened.close());
}

void read_line_reads_until_newline() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/lines.txt", file)), "a create succeeds");
    basic::String first("one");
    basic::String second("two");
    expect(ok(file.write_line(first)), "the first line writes");
    expect(ok(file.write_line(second)), "the second line writes");
    static_cast<void>(file.close());

    basic::files::File reopened;
    expect(ok(basic::files::open("/lines.txt", reopened)), "the file reopens");
    basic::String line;
    expect(ok(reopened.read_line(line)), "the first line reads");
    expect(line.length() == 3 && std::string_view(line.data(), line.length()) == "one",
           "the first line is exact");
    expect(ok(reopened.read_line(line)), "the second line reads");
    expect(line.length() == 3 && std::string_view(line.data(), line.length()) == "two",
           "the second line is exact");
    // end of file: no more lines
    expect(!ok(reopened.read_line(line)) || line.is_empty(), "no third line");
    static_cast<void>(reopened.close());
}

void read_line_handles_a_partial_final_line() {
    reset();
    basic::files::File file;
    expect(ok(basic::files::create("/partial.txt", file)), "a create succeeds");
    // write the raw bytes without a trailing newline via write_byte
    expect(ok(file.write_byte('a')), "the first byte writes");
    expect(ok(file.write_byte('b')), "the second byte writes");
    static_cast<void>(file.close());

    basic::files::File reopened;
    expect(ok(basic::files::open("/partial.txt", reopened)), "the file reopens");
    basic::String line;
    expect(ok(reopened.read_line(line)), "the partial line reads");
    expect(line.length() == 2 && std::string_view(line.data(), line.length()) == "ab",
           "the partial line is exact");
    static_cast<void>(reopened.close());
}

// ---------------------------------------------------------------------------
// access honesty
// ---------------------------------------------------------------------------

void read_only_volume_refuses_write() {
    reset();
    volume.read_only = true;
    basic::files::File file;
    expect(!ok(basic::files::create("/ro.txt", file)), "a create on a read-only volume fails");
    volume.read_only = false;
}

void double_open_of_an_open_file_is_refused() {
    reset();
    basic::files::File first;
    expect(ok(basic::files::create("/busy.txt", first)), "a create succeeds");
    basic::files::File second;
    expect(!ok(basic::files::open("/busy.txt", second)), "a second open of an open file fails");
    static_cast<void>(first.close());
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"open and exists", &open_and_exists},
    {"open existing is not recreated", &open_existing_is_not_created},
    {"create on an existing path is refused", &create_existing_is_refused},
    {"remove works and reports missing", &remove_works_and_reports_missing},
    {"invalid paths are refused", &invalid_paths_are_refused},
    {"write then read back", &write_then_read_back},
    {"write_line adds a newline", &write_line_adds_newline},
    {"read_line refuses an over-length line", &read_line_refuses_an_over_length_line},
    {"read_line reads until newline", &read_line_reads_until_newline},
    {"read_line handles a partial final line", &read_line_handles_a_partial_final_line},
    {"read-only volume refuses a write", &read_only_volume_refuses_write},
    {"a double open is refused", &double_open_of_an_open_file_is_refused},
};

const mm::test::registrar reg{"basic.files", cases};

}  // namespace
