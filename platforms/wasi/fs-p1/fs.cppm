// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <wasi/api.h>

export module platform.wasi.fs.p1;

import mm.fs.local;
import platform.wasi.fs;

// A named, non-exported namespace rather than an unnamed one: Clang emits an
// interface unit's unnamed-namespace objects again in every importer, and a
// provider object must exist exactly once.
namespace platform::wasi::fs_p1 {

// The grant's rights, as Preview 1 reports them.
bool writable(int descriptor) {
    __wasi_fdstat_t rights{};
    if (__wasi_fd_fdstat_get(static_cast<__wasi_fd_t>(descriptor), &rights) !=
        __WASI_ERRNO_SUCCESS)
        return false;
    return platform::wasi::fs_testing::writable_rights(rights.fs_rights_base,
                                                       rights.fs_rights_inheriting);
}

platform::wasi::fs::GrantedLocal local{&writable};

struct Register {
    Register() { mm::fs::local::set_provider(local); }
};

const Register registered;

}  // namespace platform::wasi::fs_p1
