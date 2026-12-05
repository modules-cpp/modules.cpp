// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <system_error>

module platform.linux.fs;

import mm.fs;
import mm.fs.directory;
import mm.fs.local;
import mm.fs.native;
import platform.linux.map;

namespace platform::linux::fs_testing {

mm::fs::Status status_of(std::error_code error) {
    using mm::fs::Status;
    if (!error) return Status::Ok;
    if (error == std::errc::no_such_file_or_directory) return Status::NotFound;
    if (error == std::errc::file_exists) return Status::Exists;
    if (error == std::errc::not_a_directory) return Status::NotDirectory;
    if (error == std::errc::is_a_directory) return Status::IsDirectory;
    if (error == std::errc::directory_not_empty) return Status::NotEmpty;
    if (error == std::errc::no_space_on_device) return Status::NoSpace;
    if (error == std::errc::read_only_file_system || error == std::errc::permission_denied ||
        error == std::errc::operation_not_permitted)
        return Status::ReadOnly;
    if (error == std::errc::filename_too_long) return Status::NameTooLong;
    if (error == std::errc::too_many_files_open ||
        error == std::errc::too_many_files_open_in_system)
        return Status::TooMany;
    if (error == std::errc::device_or_resource_busy) return Status::Busy;
    if (error == std::errc::cross_device_link) return Status::CrossVolume;
    return Status::TransportError;
}

}  // namespace platform::linux::fs_testing

namespace platform::linux::fs_provider {

namespace {

using fs_testing::status_of;
using mm::fs::Status;

// A file's time, as seconds since 1970-01-01 UTC, and its owner's write
// permission: the host metadata the shared volume leaves to the platform.
// libstdc++'s file_clock converts to system_clock with clock_cast.
void metadata(const std::filesystem::path& full, const std::filesystem::file_status& found,
              mm::fs::Stat& stat) {
    std::error_code error;
    const auto written = std::filesystem::last_write_time(full, error);
    if (!error) {
        const auto system = std::chrono::clock_cast<std::chrono::system_clock>(written);
        const auto seconds =
            std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count();
        stat.modified = seconds > 0 ? static_cast<std::uint64_t>(seconds) : 0;
    }
    stat.read_only = (found.permissions() & std::filesystem::perms::owner_write) ==
                     std::filesystem::perms::none;
}

[[nodiscard]] Status attach_volume(const std::filesystem::path& root, bool read_only,
                                   bool contain_symlinks, mm::fs::Volume*& volume) {
    for (auto& candidate : volumes) {
        if (candidate.in_use()) continue;
        const auto status = candidate.attach(root, read_only, contain_symlinks, host);
        if (status == Status::Ok) volume = &candidate;
        return status;
    }
    return Status::TooMany;
}

[[nodiscard]] Status detach_volume(mm::fs::Volume& volume) {
    for (auto& candidate : volumes) {
        if (&candidate != &volume || !candidate.in_use()) continue;
        candidate.detach();
        return Status::Ok;
    }
    return Status::BadArgument;
}

}  // namespace

const mm::fs::directory::Host host{&status_of, &metadata};

// The device map's directory.0, or the working directory when the map names
// none. A map that failed to resolve is the map's fault, reported as
// BadArgument as every other Linux provider reports it.
Status LocalProvider::attach(const mm::fs::local::Options& options, mm::fs::Volume*& volume) {
    const auto& resolution = platform::linux::resolve();
    std::filesystem::path root;
    bool writable = true;
    if (resolution.status == platform::linux::MapStatus::Ok && resolution.map != nullptr &&
        !resolution.map->directories.empty()) {
        root = resolution.map->directories.front().path;
        writable = resolution.map->directories.front().writable;
    } else if (resolution.status == platform::linux::MapStatus::Ok ||
               resolution.status == platform::linux::MapStatus::NoDefaults) {
        std::error_code error;
        root = std::filesystem::current_path(error);
        if (error) return status_of(error);
    } else {
        return Status::BadArgument;
    }
    return attach_volume(root, options.read_only || !writable, true, volume);
}

Status LocalProvider::detach(mm::fs::Volume& volume) { return detach_volume(volume); }

Status NativeProvider::attach(std::string_view root, const mm::fs::native::Options& options,
                              mm::fs::Volume*& volume) {
    const std::filesystem::path directory{root};
    if (!directory.is_absolute()) return Status::BadArgument;
    return attach_volume(directory, options.read_only, options.contain_symlinks, volume);
}

Status NativeProvider::detach(mm::fs::Volume& volume) { return detach_volume(volume); }

}  // namespace platform::linux::fs_provider
