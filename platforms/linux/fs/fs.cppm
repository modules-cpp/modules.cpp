// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <array>
#include <filesystem>
#include <string_view>
#include <system_error>

export module platform.linux.fs;

import mm.fs;
import mm.fs.directory;
import mm.fs.local;
import mm.fs.native;
import platform.linux.map;

export namespace platform::linux::fs_testing {

// The Status a std::filesystem or stream error maps to: the table the
// provider uses for every failure the host reports.
[[nodiscard]] mm::fs::Status status_of(std::error_code error);

}  // namespace platform::linux::fs_testing

// A named, non-exported namespace rather than an unnamed one, as
// docs/modules-c++20.mdy requires of a provider's objects in an interface unit.
namespace platform::linux::fs_provider {

// mm.fs.local: the device map's directory.0, or the working directory.
class LocalProvider final : public mm::fs::local::Provider {
public:
    [[nodiscard]] mm::fs::Status attach(const mm::fs::local::Options& options,
                                        mm::fs::Volume*& volume) override;
    [[nodiscard]] mm::fs::Status detach(mm::fs::Volume& volume) override;
};

// mm.fs.native: any absolute directory.
class NativeProvider final : public mm::fs::native::Provider {
public:
    [[nodiscard]] mm::fs::Status attach(std::string_view root,
                                        const mm::fs::native::Options& options,
                                        mm::fs::Volume*& volume) override;
    [[nodiscard]] mm::fs::Status detach(mm::fs::Volume& volume) override;
};

// The host's half of every volume: its error table and its metadata.
extern const mm::fs::directory::Host host;

std::array<mm::fs::directory::DirectoryVolume, 4> volumes;
LocalProvider local;
NativeProvider native;

struct Register {
    Register() {
        mm::fs::local::set_provider(local);
        mm::fs::native::set_provider(native);
    }
};

const Register registered;

}  // namespace platform::linux::fs_provider
