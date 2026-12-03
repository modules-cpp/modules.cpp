// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

export module basic.array;

import basic;
import basic.runtime;
import basic.config;

// The `basic.array` module — a fixed-capacity array layer over a single
// bump-pool.
//
// The pool is one pool with two shares: arrays allocate in the array share and
// `basic.list` allocates in the list share, over the same bump allocator.
// Both shares run the same frontier discipline, which is the discipline of
// C++ destruction order: each resource releases its own reservation in its
// destructor, so there is no live stack and no scope-exit release to miss.
// `detail::leave_scope` remains as the name the driver's splices call, as a
// deliberate no-op.
//
// The bodies live in src/array_pool.cpp (the pool) and src/basic.array.cpp
// (the classes): this file is the interface, the implementation is the
// implementation.

export namespace basic::array {

// Spec 19.1: the limits, from the target configuration.  The list share is
// named here because the pool that holds both shares lives in this module.
constexpr int max_length = basic::config::array_max_length;
constexpr int storage_bytes = basic::config::array_storage_bytes;
constexpr int list_storage_bytes = basic::config::list_storage_bytes;

// The element charges of spec 19.4, from the target configuration.  The
// static assertions below are the configuration-load check of spec 24.3: a
// charge that understates the runtime's real element size is rejected.
constexpr int element_int = basic::config::array_elem_int;
constexpr int element_byte = basic::config::array_elem_byte;
constexpr int element_char = basic::config::array_elem_char;
constexpr int element_bool = basic::config::array_elem_bool;
constexpr int element_float = basic::config::array_elem_float;
constexpr int element_string = basic::config::array_elem_string;

static_assert(max_length >= 1, "max_length must be at least 1");
static_assert(storage_bytes > 0, "storage_bytes is not positive");
// The pool hands out four-byte-class blocks on four-byte boundaries, so the
// configured alignment and the four-byte-class charges must cover that.
static_assert(basic::config::pool_alignment >= 4,
              "pool_alignment understates the pool's four-byte class");
static_assert(element_int % 4 == 0 && element_float % 4 == 0 && element_string % 4 == 0,
              "a four-byte-class element charge must be a multiple of 4");
static_assert(basic::config::list_elem_int % 4 == 0 &&
                  basic::config::list_elem_float % 4 == 0 &&
                  basic::config::list_elem_string % 4 == 0,
              "a four-byte-class list element charge must be a multiple of 4");
static_assert(sizeof(int) <= element_int,
              "element_int understates sizeof(int)");
static_assert(sizeof(basic::byte) <= element_byte,
              "element_byte understates sizeof(basic::byte)");
static_assert(sizeof(char) <= element_char,
              "element_char understates sizeof(char)");
static_assert(sizeof(bool) <= element_bool,
              "element_bool understates sizeof(bool)");
static_assert(sizeof(float) <= element_float,
              "element_float understates sizeof(float)");
static_assert(sizeof(basic::String) <= element_string,
              "element_string understates sizeof(basic::String)");
static_assert(alignof(int) <= 4, "int is not a four-byte-class element");
static_assert(alignof(basic::byte) <= 1, "basic::byte is not a one-byte-class element");
static_assert(alignof(char) <= 1, "char is not a one-byte-class element");
static_assert(alignof(bool) <= 1, "bool is not a one-byte-class element");
static_assert(alignof(float) <= 4, "float is not a four-byte-class element");
static_assert(alignof(basic::String) <= 4, "basic::String is not a four-byte-class element");

namespace detail {

// The reservation a resource owns: the pool offset, the block's size, the
// alignment class it came from, and the share it came from.  It is stored
// inside the resource — the pool keeps no registry — and is handed back to the
// pool by the resource's destructor.
struct Block {
    int offset = 0;
    int bytes = 0;
    int alignment_class = 0;
    int region = 0;
};

constexpr int pool_array_region = 0;
constexpr int pool_list_region = 1;

// Allocates `bytes` (>= 1) of `alignment_class` (1 or 4) from `region` (0 or
// 1).  Failure reports through basic::runtime::fail rather than returning an
// error — the pool allocates nothing else, so a diagnostic that could itself
// fail would be a trap.
void* pool_allocate(int bytes, int alignment_class, int region, const char* file,
                    int line, int column, Block& out_block);

// Releases a block back onto the bump frontier.  A block that is not at its
// frontier has already been released or is already free — in both cases the
// call is a no-op, so the same release twice can never double-free.
void pool_release(Block block);

// The release the driver's splices call (spec 20.6).  Resources release their
// own storage in their destructors — destruction order is exactly the LIFO
// discipline of the pool — so this is deliberately a no-op.  It is kept so the
// driver's splices keep compiling and keep nothing to release.
void leave_scope(int count);

}  // namespace detail

// The six array classes. Non-copyable, non-movable: the pool is owned by the
// module, so a copy would silently alias the same storage.  Each class
// releases its reservation in its destructor.
class Int {
public:
    explicit Int(int length, int fill,
                 std::source_location at = std::source_location::current());
    ~Int() { if (data_ != nullptr) detail::pool_release(block_); }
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
    detail::Block block_;
    int* data_;
};

class Byte {
public:
    explicit Byte(int length, basic::byte fill,
                  std::source_location at = std::source_location::current());
    ~Byte() { if (data_ != nullptr) detail::pool_release(block_); }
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
    detail::Block block_;
    basic::byte* data_;
};

class Char {
public:
    explicit Char(int length, char fill,
                  std::source_location at = std::source_location::current());
    ~Char() { if (data_ != nullptr) detail::pool_release(block_); }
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
    detail::Block block_;
    char* data_;
};

class Bool {
public:
    explicit Bool(int length, bool fill,
                  std::source_location at = std::source_location::current());
    ~Bool() { if (data_ != nullptr) detail::pool_release(block_); }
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
    detail::Block block_;
    bool* data_;
};

class String {
public:
    explicit String(int length, const basic::String& fill,
                    std::source_location at = std::source_location::current());
    ~String() { if (data_ != nullptr) detail::pool_release(block_); }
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
    detail::Block block_;
    basic::String* data_;
};

class Float {
public:
    explicit Float(int length, float fill,
                   std::source_location at = std::source_location::current());
    ~Float() { if (data_ != nullptr) detail::pool_release(block_); }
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
    detail::Block block_;
    float* data_;
};

}  // namespace basic::array
