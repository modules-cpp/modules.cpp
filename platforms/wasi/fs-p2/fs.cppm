// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
export module platform.wasi.fs.p2;

import mm.fs.local;
import platform.wasi.fs;

// A named, non-exported namespace rather than an unnamed one: Clang emits an
// interface unit's unnamed-namespace objects again in every importer, and a
// provider object must exist exactly once.
namespace platform::wasi::fs_p2 {

// Preview 2's libc has no call for a grant's rights: no check, so the grant
// is taken as writable and a refused write answers ReadOnly from its result.
platform::wasi::fs::GrantedLocal local{nullptr};

struct Register {
    Register() { mm::fs::local::set_provider(local); }
};

const Register registered;

}  // namespace platform::wasi::fs_p2
