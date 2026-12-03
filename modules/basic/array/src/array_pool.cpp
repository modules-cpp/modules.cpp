// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

module basic.array;

import basic;
import basic.runtime;

namespace basic::array::detail {
namespace {

// A block is the pool reservation a resource owns: where it lives and what it
// is.  It is stored inside the resource itself (the pool never keeps a
// registry), so an 8 MB live-block stack is not needed.

// One pool, two shares: the array share is `[0, storage_bytes)` and the
// list share is the rest, `[storage_bytes, storage_bytes + list_storage_bytes)`.
// The bump runs from both ends of a share — one-byte-class blocks come off
// the low end, four-byte-class blocks off the high end — so a program whose
// arrays peak at the array budget and whose lists peak at the list budget
// fits the pool exactly.
constexpr int array_share = storage_bytes;
constexpr int list_share = list_storage_bytes;
constexpr int pool_bytes = array_share + list_share;

alignas(std::max_align_t) unsigned char pool[pool_bytes];

// The two runtime bump frontiers, one per share, one per alignment class's end.
// Each share owns a low frontier (one-byte-class blocks grow up from it) and
// a high frontier (four-byte-class blocks grow down from it).
struct Region {
    int low;
    int high;
    const char* exhausted;
    const char* bad_length;
    const char* bad_alignment_class;
    const char* misaligned;
};

Region regions[2] = {
    {0, array_share, "array storage exhausted", "array length negative",
     "array alignment class", "array allocation misaligned"},
    {array_share, pool_bytes, "list storage exhausted", "list length negative",
     "list alignment class", "list allocation misaligned"},
};

// Releases a block back onto the bump frontier.  A released block is always at
// the bump frontier of its alignment class (LIFO release, in reverse
// destruction order), so the frontier for that class is retracted to hand the
// space back to every later allocation.  A block that is not at its frontier
// has already been released — leave it — or the discipline has been broken,
// and only the latter is refused loudly.
void release_block(Block block) {
    Region& share = regions[block.region];
    if (block.alignment_class == 4 && block.offset == share.high) {
        // The block sits at the high frontier: hand its space back.
        share.high = block.offset + block.bytes;
    } else if (block.alignment_class == 1 && block.offset + block.bytes == share.low) {
        // The block sits at the low frontier: hand its space back.
        share.low = block.offset;
    }
}

}  // namespace

void* pool_allocate(int bytes, int alignment_class, int region, const char* file,
                    int line, int column, Block& out_block) {
    if (region != pool_array_region && region != pool_list_region) {
        basic::runtime::fail("pool region", file, line, column);
    }
    Region& share = regions[region];
    if (bytes < 1) {
        basic::runtime::fail(share.bad_length, file, line, column);
    }
    if (alignment_class != 1 && alignment_class != 4) {
        basic::runtime::fail(share.bad_alignment_class, file, line, column);
    }
    if (bytes > share.high - share.low) {
        basic::runtime::fail(share.exhausted, file, line, column);
    }
    if (alignment_class == 4 && (bytes % 4) != 0) {
        basic::runtime::fail(share.misaligned, file, line, column);
    }

    int offset = 0;

    if (alignment_class == 1) {
        offset = share.low;
        share.low += bytes;
    } else {
        offset = (share.high - bytes) & ~3;
        if (offset < share.low || offset > share.high - bytes) {
            basic::runtime::fail(share.exhausted, file, line, column);
        }
        if ((offset % 4) != 0) {
            basic::runtime::fail(share.misaligned, file, line, column);
        }
        share.high = offset;
    }

    out_block.offset = offset;
    out_block.bytes = bytes;
    out_block.alignment_class = alignment_class;
    out_block.region = region;

    return static_cast<void*>(pool + offset);
}

void pool_release(Block block) {
    release_block(block);
}

// The release the splices call (spec 20.6).  Resources release their own
// storage in their destructors — the LIFO discipline of the pool is the exact
// discipline of C++ destruction order, so the spliced call is redundant for
// correctness and is deliberately a no-op.  It is kept, in its former shape,
// so the driver's splices keep compiling and keep nothing to release.
void leave_scope(int count) {
    static_cast<void>(count);
}

}  // namespace basic::array::detail
