// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <system_error>
#include <wasi/api.h>
#include <wasi/libc-find-relpath.h>

module platform.wasi.fs;

import mm.fs;
import mm.fs.directory;
import mm.fs.local;

namespace platform::wasi::fs_testing {

mm::fs::Status status_of(std::error_code error) {
    using mm::fs::Status;
    if (!error) return Status::Ok;
    // Capability refusals first, by WASI's own constants: ENOTCAPABLE has no
    // std::errc, and EPERM here is a lookup the runtime will not resolve.
    if (error.category() == std::generic_category()) {
        if (error.value() == ENOTCAPABLE) return Status::ReadOnly;
        if (error.value() == EPERM) return Status::NotFound;
    }
    if (error == std::errc::no_such_file_or_directory) return Status::NotFound;
    if (error == std::errc::file_exists) return Status::Exists;
    if (error == std::errc::not_a_directory) return Status::NotDirectory;
    if (error == std::errc::is_a_directory) return Status::IsDirectory;
    if (error == std::errc::directory_not_empty) return Status::NotEmpty;
    if (error == std::errc::no_space_on_device) return Status::NoSpace;
    if (error == std::errc::read_only_file_system || error == std::errc::permission_denied)
        return Status::ReadOnly;
    if (error == std::errc::filename_too_long) return Status::NameTooLong;
    if (error == std::errc::too_many_files_open ||
        error == std::errc::too_many_files_open_in_system)
        return Status::TooMany;
    if (error == std::errc::device_or_resource_busy) return Status::Busy;
    if (error == std::errc::cross_device_link) return Status::CrossVolume;
    if (error == std::errc::function_not_supported) return Status::Unsupported;
    return Status::TransportError;
}

bool writable_rights(std::uint64_t base, std::uint64_t inheriting) {
    return (base & __WASI_RIGHTS_PATH_CREATE_FILE) != 0 &&
           (inheriting & __WASI_RIGHTS_FD_WRITE) != 0;
}

}  // namespace platform::wasi::fs_testing

namespace platform::wasi::fs_provider {

namespace {

using fs_testing::status_of;
using mm::fs::Status;

// A file's time as seconds since 1970-01-01 UTC. WASI has no owner
// permission bits, so read_only stays the volume's own flag.
void metadata(const std::filesystem::path& full, const std::filesystem::file_status&,
              mm::fs::Stat& stat) {
    std::error_code error;
    const auto written = std::filesystem::last_write_time(full, error);
    if (error) return;
    const auto system = std::chrono::file_clock::to_sys(written);
    const auto seconds =
        std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count();
    stat.modified = seconds > 0 ? static_cast<std::uint64_t>(seconds) : 0;
}

}  // namespace

const mm::fs::directory::Host host{&status_of, &metadata};

// The run's "." grant, found the way wasi-libc resolves a relative path.
// No grant is NotFound: the program has no local storage. The guest sees
// the grant as its working directory, "/".
Status LocalProvider::attach(const mm::fs::local::Options& options, mm::fs::Volume*& attached) {
    if (volume.in_use()) return Status::TooMany;
    const char* prefix = nullptr;
    char relative_buffer[8] = {};
    char* relative = relative_buffer;
    const int grant =
        __wasilibc_find_relpath(".", &prefix, &relative, sizeof relative_buffer);
    if (grant < 0) return Status::NotFound;
    __wasi_fdstat_t rights{};
    if (__wasi_fd_fdstat_get(static_cast<__wasi_fd_t>(grant), &rights) != __WASI_ERRNO_SUCCESS)
        return Status::TransportError;
    const bool writable =
        fs_testing::writable_rights(rights.fs_rights_base, rights.fs_rights_inheriting);
    std::error_code error;
    const auto root = std::filesystem::current_path(error);
    if (error) return status_of(error);
    const auto status = volume.attach(root, options.read_only || !writable, true, host);
    if (status == Status::Ok) attached = &volume;
    return status;
}

Status LocalProvider::detach(mm::fs::Volume& attached) {
    if (&attached != &volume || !volume.in_use()) return Status::BadArgument;
    volume.detach();
    return Status::Ok;
}

}  // namespace platform::wasi::fs_provider
