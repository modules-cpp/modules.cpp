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

struct Block {
    int offset;
    int bytes;
    int alignment_class;
    int region;
};

// One pool, two shares: the array share is `[0, array_storage_bytes)` and the
// list share is the rest, `[array_storage_bytes, array_storage_bytes +
// list_share_bytes)`. The bump runs from both ends of a share — one-byte-class
// blocks come off the low end, four-byte-class blocks off the high end — so a
// program whose arrays peak at the array budget and whose lists peak at the
// list budget fits the pool exactly. `leave_scope` releases the last blocks
// of either share and reclaims the space at the frontier, so freed space is
// usable by every later allocation, not stranded.
constexpr int array_share = array_storage_bytes;
constexpr int list_share = list_share_bytes;
constexpr int pool_bytes = array_share + list_share;

constexpr int max_blocks = pool_bytes;
static_assert(max_blocks > 0, "pool storage must admit at least one block");

alignas(std::max_align_t) unsigned char pool[pool_bytes];

Block live_blocks[max_blocks];

// The bump is tracked per share, and each alignment class bumps from its own
// end of the share: one-byte-class blocks come off the low end, four-byte-class
// blocks off the high end. This is what makes an exact-peak allocation fit the
// share exactly, and it is why cross-class reuse never strands space: the
// only blocks a scope can release are the top of the live stack, so the
// released block is always at the bump frontier of its alignment class, and
// retracting the frontier reclaims the space for every later allocation.

// The four messages a share can give out with are named here and not built at
// the failure point: the pool allocates nothing (R8), and a diagnostic that
// allocates is a diagnostic that can itself fail.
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

int live_count = 0;

void push_live(int offset, int bytes, int alignment_class, int region) {
    if (live_count >= max_blocks) {
        basic::runtime::fail(regions[region].exhausted, "", 0, 0);
    }
    live_blocks[live_count].offset = offset;
    live_blocks[live_count].bytes = bytes;
    live_blocks[live_count].alignment_class = alignment_class;
    live_blocks[live_count].region = region;
    ++live_count;
}

// Releases one block and hands its space back to the bump. A released block
// is always at the bump frontier of its alignment class (LIFO release), so
// retracting the frontier reclaims the space for every later allocation. A
// mid-region release violates the discipline — refuse it loudly rather than
// strand the space.
void release_block(Block block) {
    Region& share = regions[block.region];
    if (block.alignment_class == 4 && block.offset == share.high) {
        // The block sits at the high frontier (above share.high): hand its
        // space back to the bump — the four-byte-class free space is
        // everything below share.high.
        share.high = block.offset + block.bytes;
    } else if (block.alignment_class == 1 && block.offset + block.bytes == share.low) {
        // The block sits at the low frontier (below share.low): hand its
        // space back to the bump — the one-byte-class free space is
        // everything above share.low.
        share.low = block.offset;
    } else {
        basic::runtime::fail("pool release misaligned", "", 0, 0);
    }
}

}  // namespace

void* pool_allocate(int bytes, int alignment_class, int region, const char* file,
                    int line, int column) {
    if (region != pool_array_region && region != pool_list_region) {
        basic::runtime::fail("pool region", file, line, column);
    }
    Region& share = regions[region];
    if (bytes < 0) {
        basic::runtime::fail(share.bad_length, file, line, column);
    }
    if (bytes == 0) {
        return nullptr;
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

    push_live(offset, bytes, alignment_class, region);
    return static_cast<void*>(pool + offset);
}

void pool_release(int count) {
    if (count < 0) {
        basic::runtime::fail("pool scope release underflow", "", 0, 0);
    }
    if (count > live_count) {
        basic::runtime::fail("pool scope release underflow", "", 0, 0);
    }
    for (int i = 0; i < count; ++i) {
        Block block = live_blocks[--live_count];
        release_block(block);
    }
}

void leave_scope(int count) {
    pool_release(count);
}

}  // namespace basic::array::detail
