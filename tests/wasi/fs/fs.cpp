// platform.wasi.fs over a run's "." grant.
//
// The runner stages tests/wasi/fs/fixtures at that path in a fresh private
// root and grants the root as the guest's ".", which the guest sees as "/".
// mm.fs.local mounts it at /data.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

import mm.fs;
import mm.fs.conformance;
import mm.fs.directory;
import mm.fs.local;
import mm.test;
import platform.wasi.fs;

namespace {

using mm::fs::Access;
using mm::fs::Disposition;
using mm::fs::Status;
using mm::test::expect;

constexpr std::string_view fixtures = "/data/tests/wasi/fs/fixtures";

[[nodiscard]] std::string under(std::string_view base, std::string_view leaf) {
    return std::string{base} + "/" + std::string{leaf};
}

[[nodiscard]] std::span<const std::byte> bytes(std::string_view text) {
    return std::as_bytes(std::span<const char>{text.data(), text.size()});
}

// Each case mounts and unmounts; a failed expectation can leave /data
// mounted, so every case starts by clearing it.
void mount_data() {
    static_cast<void>(mm::fs::local::unmount("/data"));
    expect(mm::fs::local::mount("/data") == Status::Ok, "the grant mounts at /data");
}

void the_grant_is_the_local_storage() {
    mount_data();
    mm::fs::Stat stat;
    expect(mm::fs::stat("/data", stat) == Status::Ok && stat.kind == mm::fs::Kind::Directory &&
               !stat.read_only,
           "it is a writable directory");
    expect(mm::fs::stat(under(fixtures, "existing.txt"), stat) == Status::Ok && stat.size == 9,
           "the staged fixture is at its project path");
    expect(mm::fs::local::mount("/second") == Status::TooMany,
           "one volume at a time");
    expect(mm::fs::local::unmount("/data") == Status::Ok, "it unmounts");
}

void conformance_passes_in_the_grant() {
    mount_data();
    mm::fs::conformance::Report report;
    expect(mm::fs::conformance::run("/data", report) == Status::Ok, "the checks run");
    expect(report.passed > 0 && report.failed == 0,
           std::string{"every check passes on WASI; first failure: "} +
               std::string{report.first_failure});
    expect(mm::fs::local::unmount("/data") == Status::Ok, "it unmounts");
}

void open_create_and_remove_against_what_is_there() {
    mount_data();
    mm::fs::File file;
    const auto missing = under(fixtures, "missing.txt");
    const auto existing = under(fixtures, "existing.txt");
    const auto folder = under(fixtures, "folder");

    expect(mm::fs::open(missing, Access::Read, Disposition::OpenExisting, file) ==
               Status::NotFound,
           "a missing file does not open");
    expect(mm::fs::remove(missing) == Status::NotFound, "nor is it removed");
    expect(mm::fs::open(under(fixtures, "absent/new.txt"), Access::Write, Disposition::CreateNew,
                        file) == Status::NotFound,
           "nothing is created in a missing directory");

    expect(mm::fs::open(folder, Access::Read, Disposition::OpenExisting, file) ==
               Status::IsDirectory,
           "a directory does not open as a file");
    expect(mm::fs::open(folder, Access::Write, Disposition::CreateNew, file) ==
               Status::IsDirectory,
           "nor is a file created over it");
    expect(mm::fs::remove(folder) == Status::NotEmpty, "a directory with a file is not removed");

    expect(mm::fs::open(existing, Access::Write, Disposition::CreateNew, file) == Status::Exists,
           "CreateNew refuses an existing file");
    std::array<std::byte, 16> buffer{};
    std::size_t count = 0;
    expect(mm::fs::open(existing, Access::Read, Disposition::OpenExisting, file) == Status::Ok &&
               file.read(buffer, count) == Status::Ok && count == 9 && file.close() == Status::Ok,
           "an existing file opens and reads");

    const auto made = under(fixtures, "made.txt");
    expect(mm::fs::open(made, Access::Write, Disposition::CreateNew, file) == Status::Ok &&
               file.write(bytes("made"), count) == Status::Ok && file.close() == Status::Ok,
           "a new file is created and written");
    expect(mm::fs::remove(made) == Status::Ok && mm::fs::remove(existing) == Status::Ok,
           "a made file and an existing one are removed");
    mm::fs::Stat stat;
    expect(mm::fs::stat(existing, stat) == Status::NotFound, "and are gone");
    expect(mm::fs::local::unmount("/data") == Status::Ok, "it unmounts");
}

// A link whose target leaves the grant: the runtime refuses to resolve it,
// or containment does, and every operation through it is NotFound.
void denied_lookups_are_absent() {
    mount_data();
    std::error_code error;
    std::filesystem::create_directory_symlink("../outside", "/escape", error);
    if (error) {
        // The runtime may refuse to make the link at all; that refusal is a
        // capability denial and maps like one.
        expect(platform::wasi::fs_testing::status_of(error) == Status::NotFound ||
                   platform::wasi::fs_testing::status_of(error) == Status::ReadOnly,
               std::string{"making an escaping link is refused as a denial: "} + error.message());
    } else {
        mm::fs::Stat stat;
        mm::fs::File file;
        expect(mm::fs::stat("/data/escape", stat) == Status::NotFound &&
                   mm::fs::stat("/data/escape/x", stat) == Status::NotFound,
               "a lookup through the link is absent");
        expect(mm::fs::open("/data/escape/new.txt", Access::Write, Disposition::CreateNew, file) ==
                   Status::NotFound,
               "nothing is created through it");
        expect(mm::fs::remove("/data/escape/x") == Status::NotFound,
               "nothing is removed through it");
        std::filesystem::remove("/escape", error);
        expect(!error, "the link is removed");
    }
    expect(mm::fs::local::unmount("/data") == Status::Ok, "it unmounts");
}

// long is 32 bits here and std::streamoff 64: a CreateNew handle's C stream
// refuses 2 GiB + 1 before narrowing and keeps its position, and a reopened
// file's filebuf seeks there and tells it back. Nothing is written.
void seek_range_follows_each_streams_position_type() {
    mount_data();
    constexpr std::uint64_t beyond = (std::uint64_t{1} << 31) + 1;
    const auto path = under(fixtures, "sparse.bin");
    std::uint64_t at = 0;
    std::size_t count = 0;

    mm::fs::File created;
    expect(mm::fs::open(path, Access::ReadWrite, Disposition::CreateNew, created) == Status::Ok &&
               created.write(bytes("ab"), count) == Status::Ok,
           "a CreateNew handle writes two bytes");
    expect(created.seek(beyond) == Status::BadArgument, "the C stream refuses 2 GiB + 1");
    expect(created.tell(at) == Status::Ok && at == 2, "and keeps its position");
    expect(created.close() == Status::Ok, "it closes");

    mm::fs::File reopened;
    expect(mm::fs::open(path, Access::ReadWrite, Disposition::OpenExisting, reopened) ==
               Status::Ok,
           "the file reopens");
    expect(reopened.seek(beyond) == Status::Ok && reopened.tell(at) == Status::Ok && at == beyond,
           "the filebuf seeks to 2 GiB + 1 and tells it back");
    expect(reopened.close() == Status::Ok, "it closes");
    mm::fs::Stat stat;
    expect(mm::fs::stat(path, stat) == Status::Ok && stat.size == 2, "nothing more was written");
    expect(mm::fs::remove(path) == Status::Ok, "it is removed");
    expect(mm::fs::local::unmount("/data") == Status::Ok, "it unmounts");
}

void a_new_file_carries_the_runtime_clock() {
    mount_data();
    mm::fs::File file;
    std::size_t count = 0;
    const auto path = under(fixtures, "dated.txt");
    expect(mm::fs::open(path, Access::Write, Disposition::CreateNew, file) == Status::Ok &&
               file.write(bytes("x"), count) == Status::Ok && file.close() == Status::Ok,
           "a file is made");
    mm::fs::Stat stat;
    // 2020-01-01T00:00:00Z: any time the host stamps now is later.
    expect(mm::fs::stat(path, stat) == Status::Ok && stat.modified > 1'577'836'800,
           "its time converts to seconds since 1970");
    expect(mm::fs::remove(path) == Status::Ok, "it is removed");
    expect(mm::fs::local::unmount("/data") == Status::Ok, "it unmounts");
}

void space_is_unsupported() {
    mount_data();
    mm::fs::Space space;
    expect(mm::fs::space("/data", space) == Status::Unsupported,
           "WASI Preview 1 has no space query");
    expect(mm::fs::local::unmount("/data") == Status::Ok, "it unmounts");
}

void errors_map_to_status() {
    using platform::wasi::fs_testing::status_of;
    const auto code = [](int value) { return std::error_code{value, std::generic_category()}; };
    expect(status_of({}) == Status::Ok, "no error is Ok");
    expect(status_of(code(ENOTCAPABLE)) == Status::ReadOnly &&
               status_of(code(EACCES)) == Status::ReadOnly &&
               status_of(code(EROFS)) == Status::ReadOnly,
           "capability and permission refusals are ReadOnly");
    expect(status_of(code(EPERM)) == Status::NotFound, "a denied lookup is NotFound");
    expect(status_of(code(ENOSYS)) == Status::Unsupported, "an unimplemented call is Unsupported");
    expect(status_of(code(ENOENT)) == Status::NotFound && status_of(code(EEXIST)) == Status::Exists &&
               status_of(code(ENOTDIR)) == Status::NotDirectory &&
               status_of(code(EISDIR)) == Status::IsDirectory &&
               status_of(code(ENOTEMPTY)) == Status::NotEmpty &&
               status_of(code(ENOSPC)) == Status::NoSpace &&
               status_of(code(ENAMETOOLONG)) == Status::NameTooLong &&
               status_of(code(EMFILE)) == Status::TooMany &&
               status_of(code(EBUSY)) == Status::Busy &&
               status_of(code(EXDEV)) == Status::CrossVolume,
           "the path and limit errors map one for one, by WASI's numbers");
    expect(status_of(code(EIO)) == Status::TransportError, "anything else is TransportError");
}

void the_rights_decide_write_access() {
    using platform::wasi::fs_testing::writable_rights;
    constexpr std::uint64_t create = std::uint64_t{1} << 10;    // path_create_file
    constexpr std::uint64_t write = std::uint64_t{1} << 6;      // fd_write
    expect(writable_rights(create, write), "create on the directory and write inherited");
    expect(!writable_rights(0, write) && !writable_rights(create, 0) && !writable_rights(0, 0),
           "either one missing mounts read-only");
}

const mm::test::case_ cases[] = {
    {"the grant is the local storage", &the_grant_is_the_local_storage},
    {"conformance passes in the grant", &conformance_passes_in_the_grant},
    {"open, create, and remove against what is there",
     &open_create_and_remove_against_what_is_there},
    {"denied lookups are absent", &denied_lookups_are_absent},
    {"seek range follows each stream's position type",
     &seek_range_follows_each_streams_position_type},
    {"a new file carries the runtime clock", &a_new_file_carries_the_runtime_clock},
    {"space is unsupported", &space_is_unsupported},
    {"errors map to Status", &errors_map_to_status},
    {"the rights decide write access", &the_rights_decide_write_access},
};

const mm::test::registrar reg{"platform.wasi.fs", cases};

}  // namespace
