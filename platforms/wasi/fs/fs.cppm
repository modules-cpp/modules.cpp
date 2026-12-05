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

// Whether a directory grant with these rights lets the guest create and
// write files: path_create_file on the directory itself, and fd_write
// among the rights the files opened beneath it inherit.
[[nodiscard]] bool writable_rights(std::uint64_t base, std::uint64_t inheriting);

}  // namespace platform::wasi::fs_testing

// A named, non-exported namespace rather than an unnamed one, as
// docs/modules-c++20.mdy requires of a provider's objects in an interface unit.
namespace platform::wasi::fs_provider {

// mm.fs.local: the run's "." grant.
class LocalProvider final : public mm::fs::local::Provider {
public:
    [[nodiscard]] mm::fs::Status attach(const mm::fs::local::Options& options,
                                        mm::fs::Volume*& volume) override;
    [[nodiscard]] mm::fs::Status detach(mm::fs::Volume& volume) override;
};

extern const mm::fs::directory::Host host;

mm::fs::directory::DirectoryVolume volume;
LocalProvider local;

struct Register {
    Register() { mm::fs::local::set_provider(local); }
};

const Register registered;

}  // namespace platform::wasi::fs_provider
