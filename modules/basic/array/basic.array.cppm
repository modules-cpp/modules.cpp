// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

export module basic.array;

import basic;
import basic.runtime;

// The `basic.array` module — a fixed-capacity array layer over a single
// bump-pool.
//
// The pool is one pool with two shares (the source's spec 20.5/24.6 and the
// plan P3-3): arrays allocate in the array share and `basic.list` allocates in
// the list share, over the same bump allocator and the same LIFO `leave_scope`
// release. `basic.array` stays the pool's owner — `basic.list` names its
// share through this region id rather than carrying a pool of its own.
//
// The bodies live in src/array_pool.cpp (the pool) and src/basic.array.cpp
// (the classes): this file is the interface, the implementation is the
// implementation.

export namespace basic::array {

// Pin 1: the array share. 65536 ints = 262144 bytes; the array share is
// exactly `array_storage_bytes` — an approximation would refuse the exact
// peak, and the beginner who sized the pool by hand would not believe the
// refusal.
constexpr int array_max_length = 65536;
constexpr int array_storage_bytes = 262144;

// Pin 2: the list share the pool reserves for `basic.list`. The list module
// never allocates in the array share; it names its share through
// `pool_list_region` below. The pool is the array module's, so the reservation
// is too.
constexpr int list_share_bytes = 262144;

// Pin 3: the element byte sizes (pinned, not derived from sizeof alone).
constexpr int array_elem_int = 4;
constexpr int array_elem_byte = 1;
constexpr int array_elem_char = 1;
constexpr int array_elem_bool = 1;
constexpr int array_elem_float = 4;
constexpr int array_elem_string = 1028;

static_assert(array_max_length >= 0, "array_max_length is not a non-negative int");
static_assert(array_storage_bytes > 0, "array_storage_bytes is not positive");
static_assert(array_max_length * array_elem_int == array_storage_bytes,
              "65536 ints is exactly the array share");
static_assert(sizeof(int) == array_elem_int,
              "array_elem_int disagrees with sizeof(int)");
static_assert(sizeof(basic::byte) == array_elem_byte,
              "array_elem_byte disagrees with sizeof(basic::byte)");
static_assert(sizeof(char) == array_elem_char,
              "array_elem_char disagrees with sizeof(char)");
static_assert(sizeof(bool) == array_elem_bool,
              "array_elem_bool disagrees with sizeof(bool)");
static_assert(sizeof(float) == array_elem_float,
              "array_elem_float disagrees with sizeof(float)");
static_assert(sizeof(basic::String) == array_elem_string,
              "array_elem_string disagrees with sizeof(basic::String)");
static_assert(alignof(int) <= 4, "int is not a four-byte-class element");
static_assert(alignof(basic::byte) <= 1, "basic::byte is not a one-byte-class element");
static_assert(alignof(char) <= 1, "char is not a one-byte-class element");
static_assert(alignof(bool) <= 1, "bool is not a one-byte-class element");
static_assert(alignof(float) <= 4, "float is not a four-byte-class element");
static_assert(alignof(basic::String) <= 4, "basic::String is not a four-byte-class element");

namespace detail {

// One pool, two shares: the array share is `[0, array_storage_bytes)` and the
// list share is the rest, `[array_storage_bytes, array_storage_bytes +
// list_share_bytes)`. The bump runs from both ends of a share — one-byte-class
// blocks come off the low end, four-byte-class blocks off the high end — so a
// program whose arrays peak at the array budget and whose lists peak at the
// list budget fits the pool exactly. `leave_scope` releases the last blocks
// of either share and reclaims the space at the frontier.
constexpr int pool_array_region = 0;
constexpr int pool_list_region = 1;

// Allocates `bytes` of `alignment_class` (1 or 4) from `region` (0 or 1).
// Failure reports through basic::runtime::fail rather than returning an
// error — the pool allocates nothing else, so a diagnostic that could itself
// fail would be a trap.
void* pool_allocate(int bytes, int alignment_class, int region, const char* file,
                    int line, int column);

// Releases the last `count` blocks off the live stack, back onto the free
// list. `leave_scope` is the same name the splices call (spec 24.6): the
// program's scopes fill the stack and call this at the end.
void pool_release(int count);
void leave_scope(int count);

}  // namespace detail

// The six array classes. Non-copyable, non-movable: the pool is owned by the
// module, so a copy would silently alias the same storage.
class Int {
public:
    explicit Int(int length, int fill,
                 std::source_location at = std::source_location::current());
    Int(const Int&) = delete;
    Int& operator=(const Int&) = delete;
    Int(Int&&) = delete;
    Int& operator=(Int&&) = delete;

    int length() const;
    bool is_index(int index) const;
    int at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, int value,
             std::source_location at = std::source_location::current());
    void fill(int value);

private:
    int length_;
    int* data_;
};

class Byte {
public:
    explicit Byte(int length, basic::byte fill,
                  std::source_location at = std::source_location::current());
    Byte(const Byte&) = delete;
    Byte& operator=(const Byte&) = delete;
    Byte(Byte&&) = delete;
    Byte& operator=(Byte&&) = delete;

    int length() const;
    bool is_index(int index) const;
    basic::byte at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, basic::byte value,
             std::source_location at = std::source_location::current());
    void fill(basic::byte value);

private:
    int length_;
    basic::byte* data_;
};

class Char {
public:
    explicit Char(int length, char fill,
                  std::source_location at = std::source_location::current());
    Char(const Char&) = delete;
    Char& operator=(const Char&) = delete;
    Char(Char&&) = delete;
    Char& operator=(Char&&) = delete;

    int length() const;
    bool is_index(int index) const;
    char at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, char value,
             std::source_location at = std::source_location::current());
    void fill(char value);

private:
    int length_;
    char* data_;
};

class Bool {
public:
    explicit Bool(int length, bool fill,
                  std::source_location at = std::source_location::current());
    Bool(const Bool&) = delete;
    Bool& operator=(const Bool&) = delete;
    Bool(Bool&&) = delete;
    Bool& operator=(Bool&&) = delete;

    int length() const;
    bool is_index(int index) const;
    bool at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, bool value,
             std::source_location at = std::source_location::current());
    void fill(bool value);

private:
    int length_;
    bool* data_;
};

class String {
public:
    explicit String(int length, const basic::String& fill,
                    std::source_location at = std::source_location::current());
    String(const String&) = delete;
    String& operator=(const String&) = delete;
    String(String&&) = delete;
    String& operator=(String&&) = delete;

    int length() const;
    bool is_index(int index) const;
    basic::String at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, const basic::String& value,
             std::source_location at = std::source_location::current());
    void fill(const basic::String& value);

private:
    int length_;
    basic::String* data_;
};

class Float {
public:
    explicit Float(int length, float fill,
                   std::source_location at = std::source_location::current());
    Float(const Float&) = delete;
    Float& operator=(const Float&) = delete;
    Float(Float&&) = delete;
    Float& operator=(Float&&) = delete;

    int length() const;
    bool is_index(int index) const;
    float at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, float value,
             std::source_location at = std::source_location::current());
    void fill(float value);

private:
    int length_;
    float* data_;
};

}  // namespace basic::array
