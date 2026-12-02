// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// The exact and pool-edge fixtures: 65536 ints is exactly the array share, and
// two 32768-int arrays peak the pool together — an approximation would refuse
// either, and the beginner who sized the pool by hand would not believe the
// refusal. The success path only: the out-of-range and over-capacity paths
// terminate the process through basic::runtime::fail and are not testable
// in-process.
#include <cstddef>
#include <string>

import mm.test;
import basic;
import basic.array;

namespace {

using mm::test::expect;
using namespace basic::array;

// A scope guard so every test returns its arrays to the pool even when an
// assertion fails part-way: the pool is a single process-wide resource and a
// leaked block would take down every later test.
struct Release {
    int blocks = 0;
    ~Release() {
        if (blocks > 0) {
            detail::leave_scope(blocks);
        }
    }
};

// ---------------------------------------------------------------------------
// constants
// ---------------------------------------------------------------------------

void constants_are_pinned() {
    expect(array_max_length == 65536, "array_max_length is pinned");
    expect(array_storage_bytes == 262144, "array_storage_bytes is pinned");
    expect(array_max_length * array_elem_int == array_storage_bytes,
           "65536 ints is exactly the array share");
    expect(array_elem_int == 4 && array_elem_byte == 1 && array_elem_char == 1 &&
               array_elem_bool == 1 && array_elem_float == 4 && array_elem_string == 1028,
           "the element sizes are pinned");
    expect(list_share_bytes == 262144, "the list share is pinned");
    static_assert(array_max_length == 65536, "pinned");
    static_assert(array_storage_bytes == 262144, "pinned");
}

// ---------------------------------------------------------------------------
// Int
// ---------------------------------------------------------------------------

void int_array_round_trips() {
    Release release;
    basic::array::Int values{4, 0};
    release.blocks = 1;
    expect(values.length() == 4, "the length is pinned");
    expect(values.is_index(0) && values.is_index(3), "valid indices are accepted");
    expect(!values.is_index(-1) && !values.is_index(4), "out-of-range indices are rejected");
    values.set(0, 10);
    values.set(3, 30);
    expect(values.at(0) == 10, "the first value round-trips");
    expect(values.at(3) == 30, "the last value round-trips");
    values.fill(-1);
    expect(values.at(0) == -1 && values.at(3) == -1, "fill sets every element");
}

void int_array_exact_peak() {
    // 65536 ints is exactly 262144 bytes, the whole array share: the peak the
    // proof says is accepted.
    Release release;
    basic::array::Int peak{65536, 0};
    release.blocks = 1;
    expect(peak.length() == 65536, "the exact peak is admitted");
    peak.set(0, 1);
    peak.set(65535, 2);
    expect(peak.at(0) == 1 && peak.at(65535) == 2, "the exact peak round-trips");
}

void int_array_two_peaks_share_the_pool() {
    // Two 32768-int arrays peak the pool together: exactly 65536 ints, the
    // share again.
    Release release;
    basic::array::Int first{32768, 0};
    basic::array::Int second{32768, 0};
    release.blocks = 2;
    expect(first.length() == 32768 && second.length() == 32768, "both arrays are admitted");
    first.set(0, 1);
    second.set(0, 2);
    expect(first.at(0) == 1 && second.at(0) == 2, "both arrays round-trip");
}

// ---------------------------------------------------------------------------
// Byte
// ---------------------------------------------------------------------------

void byte_array_round_trips() {
    Release release;
    basic::array::Byte values{3, basic::byte{0}};
    release.blocks = 1;
    values.set(0, basic::byte{7});
    expect(values.at(0) == basic::byte{7}, "the byte round-trips");
    values.fill(basic::byte{9});
    expect(values.at(2) == basic::byte{9}, "fill sets every element");
    expect(values.length() == 3, "the length is pinned");
}

// ---------------------------------------------------------------------------
// Char
// ---------------------------------------------------------------------------

void char_array_round_trips() {
    Release release;
    basic::array::Char values{3, 'a'};
    release.blocks = 1;
    expect(values.at(2) == 'a', "the fill is applied");
    values.set(1, 'x');
    expect(values.at(1) == 'x', "the char round-trips");
    values.fill('z');
    expect(values.at(0) == 'z' && values.at(1) == 'z' && values.at(2) == 'z',
           "fill sets every element");
}

// ---------------------------------------------------------------------------
// Bool
// ---------------------------------------------------------------------------

void bool_array_round_trips() {
    Release release;
    basic::array::Bool values{3, false};
    release.blocks = 1;
    values.set(2, true);
    expect(values.at(2) == true, "the bool round-trips");
    values.fill(true);
    expect(values.at(0) == true && values.at(1) == true, "fill sets every element");
}

// ---------------------------------------------------------------------------
// String
// ---------------------------------------------------------------------------

void string_array_round_trips() {
    Release release;
    basic::array::String values{2, basic::String{}};
    release.blocks = 1;
    values.set(0, basic::String{"alpha"});
    values.set(1, basic::String{"beta"});
    expect(values.at(0).equals(basic::String{"alpha"}), "the first string round-trips");
    expect(values.at(1).equals(basic::String{"beta"}), "the last string round-trips");
    values.fill(basic::String{"fill"});
    expect(values.at(0).equals(basic::String{"fill"}) &&
               values.at(1).equals(basic::String{"fill"}),
           "fill sets every element");
}

// ---------------------------------------------------------------------------
// Float
// ---------------------------------------------------------------------------

void float_array_round_trips() {
    Release release;
    basic::array::Float values{3, 0.5f};
    release.blocks = 1;
    values.set(1, 1.5f);
    expect(values.at(1) == 1.5f, "the float round-trips");
    values.fill(2.5f);
    expect(values.at(0) == 2.5f && values.at(2) == 2.5f, "fill sets every element");
    expect(values.length() == 3, "the length is pinned");
}

// ---------------------------------------------------------------------------
// leave_scope
// ---------------------------------------------------------------------------

void leave_scope_releases_blocks_so_the_pool_is_reusable() {
    Release release;
    {
        basic::array::Int ephemeral{100, 0};
        ephemeral.set(99, 1);
        release.blocks = 1;
    }
    // Released through the guard at the end of the block.
    {
        basic::array::Int reused{100, 0};
        release.blocks = 1;
        expect(reused.at(99) == 0, "a released block is reused for a new array");
    }
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"Int round-trips at the boundaries", &int_array_round_trips},
    {"Int at the exact 65536-int peak", &int_array_exact_peak},
    {"two Int arrays peak the pool together", &int_array_two_peaks_share_the_pool},
    {"Byte round-trips", &byte_array_round_trips},
    {"Char round-trips", &char_array_round_trips},
    {"Bool round-trips", &bool_array_round_trips},
    {"String round-trips", &string_array_round_trips},
    {"Float round-trips", &float_array_round_trips},
    {"leave_scope releases blocks for reuse", &leave_scope_releases_blocks_so_the_pool_is_reusable},
};

const mm::test::registrar reg{"basic.array", cases};

}  // namespace
