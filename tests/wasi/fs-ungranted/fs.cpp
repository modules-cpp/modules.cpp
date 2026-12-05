// platform.wasi.fs with no directory grant.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026

import mm.fs;
import mm.fs.local;
import mm.test;

namespace {

using mm::fs::Status;
using mm::test::expect;

void without_a_grant_there_is_no_local_storage() {
    expect(mm::fs::local::mount("/data") == Status::NotFound,
           "mm.fs.local answers NotFound, the skip, with no grant");
    mm::fs::Volume* volume = nullptr;
    expect(mm::fs::mounted("/data", volume) == Status::NotFound && volume == nullptr,
           "and nothing is mounted");
}

const mm::test::case_ cases[] = {
    {"without a grant there is no local storage", &without_a_grant_there_is_no_local_storage},
};

const mm::test::registrar reg{"platform.wasi.fs ungranted", cases};

}  // namespace
