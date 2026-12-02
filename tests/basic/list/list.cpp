// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// The exact and over fixtures for the list share: a 65536-int list is exactly
// the list share, and the classes share the pool with the arrays (one share
// each, never crossed). The success path only — the out-of-range and
// over-capacity paths terminate the process through basic::runtime::fail and
// are not testable in-process.
#include <cstddef>
#include <string>

import mm.test;
import basic;
import basic.array;
import basic.list;

namespace {

using mm::test::expect;
using namespace basic::list;

// A scope guard so every test returns its blocks to the pool even when an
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

bool capacity_status(const basic::Status& s) {
    return !s.ok() && s.code() == basic::StatusCode::capacity;
}

bool range_status(const basic::Status& s) {
    return !s.ok() && s.code() == basic::StatusCode::range;
}

// ---------------------------------------------------------------------------
// constants
// ---------------------------------------------------------------------------

void constants_are_pinned() {
    expect(list_max_length == 65536, "list_max_length is pinned");
    expect(list_storage_bytes == 262144, "list_storage_bytes is pinned");
    expect(list_max_length * list_elem_int == list_storage_bytes,
           "65536 ints is exactly the list share");
    expect(list_elem_int == 4 && list_elem_byte == 1 && list_elem_char == 1 &&
               list_elem_bool == 1 && list_elem_float == 4 && list_elem_string == 1028,
           "the element sizes are pinned");
    static_assert(list_max_length == 65536, "pinned");
    static_assert(list_storage_bytes == 262144, "pinned");
}

// ---------------------------------------------------------------------------
// Int
// ---------------------------------------------------------------------------

void int_list_round_trips() {
    Release release;
    basic::list::Int values{3};
    release.blocks = 1;
    expect(values.capacity() == 3, "the capacity is pinned");
    expect(values.size() == 0, "an empty list has size zero");
    expect(!values.is_index(0), "an empty list has no indices");
    expect(values.append(10).ok(), "an append succeeds");
    expect(values.append(20).ok(), "a second append succeeds");
    expect(values.size() == 2, "the size tracks appends");
    expect(values.at(0) == 10 && values.at(1) == 20, "appended values round-trip");
    expect(values.insert(1, 15).ok(), "an insert succeeds");
    expect(values.size() == 3, "the size tracks inserts");
    expect(values.at(0) == 10 && values.at(1) == 15 && values.at(2) == 20,
           "insert shifts the tail in order");
    expect(values.remove(1).ok(), "a remove succeeds");
    expect(values.size() == 2, "the size tracks removes");
    expect(values.at(0) == 10 && values.at(1) == 20, "remove shifts the tail back");
}

void int_list_exact_capacity() {
    // 65536 ints is exactly the list share, the peak the proof says is
    // admitted.
    Release release;
    basic::list::Int peak{65536};
    release.blocks = 1;
    expect(peak.capacity() == 65536, "the exact peak is admitted");
    for (int i = 0; i < 65536; ++i) {
        expect(peak.append(i % 100).ok(), "every append succeeds at the exact peak");
    }
    expect(peak.size() == 65536, "the exact peak fills to capacity");
    expect(peak.at(0) == 0 && peak.at(65535) == 35, "the peak round-trips");
}

void int_list_reports_capacity_when_full() {
    Release release;
    basic::list::Int values{3};
    release.blocks = 1;
    expect(values.append(1).ok(), "first append succeeds");
    expect(values.append(2).ok(), "second append succeeds");
    expect(values.append(3).ok(), "third append succeeds");
    expect(capacity_status(values.append(4)), "an over-capacity append reports capacity");
    expect(capacity_status(values.insert(0, 9)), "an over-capacity insert reports capacity");
    expect(values.size() == 3, "the full list is unchanged");
    expect(values.remove(1).ok(), "a remove frees a slot");
    expect(values.append(4).ok(), "a freed slot accepts a new value");
    expect(values.size() == 3, "the size tracks the freed slot");
}

void int_list_reports_range_outside_empty_and_full() {
    Release release;
    basic::list::Int values{2};
    release.blocks = 1;
    expect(range_status(values.remove(0)), "removing from an empty list reports range");
    expect(range_status(values.insert(-1, 1)), "inserting at a negative index reports range");
    expect(range_status(values.insert(1, 1)), "inserting past the end of an empty list reports range");
    expect(values.append(1).ok(), "an append succeeds");
    expect(values.append(2).ok(), "a second append succeeds");
    expect(range_status(values.insert(3, 3)), "inserting past the end reports range");
}

// ---------------------------------------------------------------------------
// Byte
// ---------------------------------------------------------------------------

void byte_list_round_trips() {
    Release release;
    basic::list::Byte values{3, basic::byte{0}};
    release.blocks = 1;
    expect(values.append(basic::byte{7}).ok(), "an append succeeds");
    expect(values.append(basic::byte{9}).ok(), "a second append succeeds");
    expect(values.at(0) == basic::byte{7} && values.at(1) == basic::byte{9},
           "the bytes round-trip");
    expect(values.insert(1, basic::byte{8}).ok(), "an insert succeeds");
    expect(values.size() == 3, "the size tracks inserts");
    expect(values.at(1) == basic::byte{8}, "the inserted byte lands in order");
    expect(values.remove(1).ok(), "a remove succeeds");
    expect(values.at(1) == basic::byte{9}, "the byte shifts back after remove");
}

// ---------------------------------------------------------------------------
// Char
// ---------------------------------------------------------------------------

void char_list_round_trips() {
    Release release;
    basic::list::Char values{3, 'a'};
    release.blocks = 1;
    expect(values.append('x').ok(), "an append succeeds");
    expect(values.append('y').ok(), "a second append succeeds");
    expect(values.size() == 2, "the size tracks appends");
    expect(values.insert(0, 'z').ok(), "an insert succeeds");
    expect(values.at(0) == 'z', "the inserted char lands in order");
    expect(values.remove(2).ok(), "a remove succeeds");
    expect(values.size() == 2, "the size tracks removes");
}

// ---------------------------------------------------------------------------
// Bool
// ---------------------------------------------------------------------------

void bool_list_round_trips() {
    Release release;
    basic::list::Bool values{3, false};
    release.blocks = 1;
    expect(values.append(true).ok(), "an append succeeds");
    expect(values.append(false).ok(), "a second append succeeds");
    expect(values.size() == 2, "the size tracks appends");
    expect(values.at(0) == true, "the first bool round-trips");
    expect(values.insert(1, true).ok(), "an insert succeeds");
    expect(values.at(1) == true, "the inserted bool lands in order");
}

// ---------------------------------------------------------------------------
// String
// ---------------------------------------------------------------------------

void string_list_round_trips() {
    Release release;
    basic::list::String values{3, basic::String{"fill"}};
    release.blocks = 1;
    expect(values.append(basic::String{"alpha"}).ok(), "an append succeeds");
    expect(values.append(basic::String{"beta"}).ok(), "a second append succeeds");
    expect(values.size() == 2, "the size tracks appends");
    expect(values.at(0).equals(basic::String{"alpha"}), "the first string round-trips");
    expect(values.insert(1, basic::String{"gamma"}).ok(), "an insert succeeds");
    expect(values.at(1).equals(basic::String{"gamma"}), "the inserted string lands in order");
    expect(values.remove(1).ok(), "a remove succeeds");
    expect(values.size() == 2, "the size tracks removes");
}

// ---------------------------------------------------------------------------
// Float
// ---------------------------------------------------------------------------

void float_list_round_trips() {
    Release release;
    basic::list::Float values{3, 0.5f};
    release.blocks = 1;
    expect(values.append(1.5f).ok(), "an append succeeds");
    expect(values.append(2.5f).ok(), "a second append succeeds");
    expect(values.size() == 2, "the size tracks appends");
    expect(values.insert(1, 1.75f).ok(), "an insert succeeds");
    expect(values.at(1) == 1.75f, "the inserted float lands in order");
    expect(values.remove(1).ok(), "a remove succeeds");
    expect(values.at(1) == 2.5f, "the float shifts back");
}

// ---------------------------------------------------------------------------
// shared pool — array and list share the pool without colliding
// ---------------------------------------------------------------------------

void array_and_list_share_the_pool_without_colliding() {
    // An array and a list at the same peak: one in each share, no collision.
    Release release;
    basic::array::Int array{32768, 0};
    basic::list::Int list{32768};
    release.blocks = 2;
    expect(array.length() == 32768 && list.capacity() == 32768,
           "both extremes are admitted");
    array.set(0, 1);
    expect(list.append(2).ok(), "the list appends after the array is admitted");
    expect(array.at(0) == 1 && list.at(0) == 2, "both sides round-trip");
}

const mm::test::case_ cases[] = {
    {"the constants are pinned", &constants_are_pinned},
    {"Int round-trips through append/insert/remove", &int_list_round_trips},
    {"Int at the exact 65536-int peak", &int_list_exact_capacity},
    {"Int reports capacity when full", &int_list_reports_capacity_when_full},
    {"Int reports range outside empty and full", &int_list_reports_range_outside_empty_and_full},
    {"Byte round-trips", &byte_list_round_trips},
    {"Char round-trips", &char_list_round_trips},
    {"Bool round-trips", &bool_list_round_trips},
    {"String round-trips", &string_list_round_trips},
    {"Float round-trips", &float_list_round_trips},
    {"array and list share the pool without colliding", &array_and_list_share_the_pool_without_colliding},
};

const mm::test::registrar reg{"basic.list", cases};

}  // namespace
