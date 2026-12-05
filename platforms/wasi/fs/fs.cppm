// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstdint>
#include <system_error>

export module platform.wasi.fs;

import mm.fs;
import mm.fs.directory;
import mm.fs.local;

export namespace platform::wasi::fs_testing {

// The Status a std::filesystem or stream error maps to on WASI: the errc
// table every directory provider uses, with WASI's capability refusals.
[[nodiscard]] mm::fs::Status status_of(std::error_code error);

// Preview 1's rights bits for creating a file in a directory and for
// writing a file (wasi_snapshot_preview1 rights, bits 10 and 6).
inline constexpr std::uint64_t right_path_create_file = std::uint64_t{1} << 10;
inline constexpr std::uint64_t right_fd_write = std::uint64_t{1} << 6;

// Whether a directory grant with these rights lets the guest create and
// write files: path_create_file on the directory itself, and fd_write
// among the rights the files opened beneath it inherit.
[[nodiscard]] bool writable_rights(std::uint64_t base, std::uint64_t inheriting);

}  // namespace platform::wasi::fs_testing

export namespace platform::wasi::fs {

// Whether the grant with this file descriptor may be written, asked once at
// mount. Preview 1 reads the grant's rights (platform.wasi.fs.p1); Preview
// 2's libc has no such call, and with no check the grant is taken as
// writable -- a refused write still answers ReadOnly from its own result.
using GrantCheck = bool (*)(int descriptor);

// mm.fs.local over the run's "." grant, with the volume it attaches. Not a
// provider by itself: platform.wasi.fs.p1 and platform.wasi.fs.p2 each hold
// one, with their preview's grant check, and register it.
class GrantedLocal final : public mm::fs::local::Provider {
public:
    explicit GrantedLocal(GrantCheck check) : check_(check) {}

    [[nodiscard]] mm::fs::Status attach(const mm::fs::local::Options& options,
                                        mm::fs::Volume*& volume) override;
    [[nodiscard]] mm::fs::Status detach(mm::fs::Volume& volume) override;

private:
    GrantCheck check_;
    mm::fs::directory::DirectoryVolume volume_;
};

}  // namespace platform::wasi::fs
