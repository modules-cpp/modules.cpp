// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

export module basic.list;

import basic;
import basic.runtime;
import basic.array;
import basic.config;

// The `basic.list` module — dynamic-length list classes over the shared pool.
//
// The list classes take their capacity's worth of storage when they are
// created and return it in their destructor — the LIFO discipline of C++
// destruction order is the discipline of the pool.  The bump is `basic.array`'s
// and lives there; the list classes name the list share through
// `basic::array::detail::pool_list_region` and never carry an allocator of
// their own.  `detail::leave_scope` remains as the no-op the driver's splices
// call (spec 24.6); the release a resource actually performs is its
// destructor.
//
// The bodies live in src/list_pool.cpp (the shared-pool call) and
// src/basic.list.cpp (the classes): this file is the interface, the
// implementation is the implementation.

export namespace basic::list {

// Spec 20.1 / 20.6: the limits and element charges, from the target
// configuration.  The list share is one reservation the pool makes for lists.
constexpr int max_length = basic::config::list_max_length;
constexpr int storage_bytes = basic::config::list_storage_bytes;

constexpr int element_int = basic::config::list_elem_int;
constexpr int element_byte = basic::config::list_elem_byte;
constexpr int element_char = basic::config::list_elem_char;
constexpr int element_bool = basic::config::list_elem_bool;
constexpr int element_float = basic::config::list_elem_float;
constexpr int element_string = basic::config::list_elem_string;

static_assert(max_length >= 1, "max_length is not a non-negative int");
static_assert(storage_bytes > 0, "storage_bytes is not positive");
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

// The release the program's splices call (spec 24.6).  Resources release
// their own storage in their destructors — destruction order is the LIFO
// discipline of the pool — so this remains as the no-op the splices call.  The
// name is `basic.list`'s because it is the one a program that imported
// `basic.list` and not `basic.array` can reach; the implementation delegates
// to `basic::array::detail::leave_scope`.
void leave_scope(int count);

}  // namespace detail

// The six list classes. Non-copyable, non-movable: the pool is owned by
// `basic.array`, so a copy would silently alias the same storage.
class Int {
public:
    explicit Int(int capacity,
                 std::source_location at = std::source_location::current());
    explicit Int(int capacity, int fill,
                 std::source_location at = std::source_location::current());
    Int(const Int&) = delete;
    Int& operator=(const Int&) = delete;
    Int(Int&&) = delete;
    Int& operator=(Int&&) = delete;
    ~Int() { if (data_ != nullptr) basic::array::detail::pool_release(block_); }

    int size() const;
    int capacity() const;
    bool is_index(int index) const;
    int at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, int value,
             std::source_location at = std::source_location::current());
    [[nodiscard]] basic::Status append(int value);
    [[nodiscard]] basic::Status insert(int index, int value);
    [[nodiscard]] basic::Status remove(int index);

private:
    int capacity_;
    int size_;
    basic::array::detail::Block block_;
    int* data_;
};

class Byte {
public:
    explicit Byte(int capacity,
                  std::source_location at = std::source_location::current());
    explicit Byte(int capacity, basic::byte fill,
                  std::source_location at = std::source_location::current());
    Byte(const Byte&) = delete;
    Byte& operator=(const Byte&) = delete;
    Byte(Byte&&) = delete;
    Byte& operator=(Byte&&) = delete;
    ~Byte() { if (data_ != nullptr) basic::array::detail::pool_release(block_); }

    int size() const;
    int capacity() const;
    bool is_index(int index) const;
    basic::byte at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, basic::byte value,
             std::source_location at = std::source_location::current());
    [[nodiscard]] basic::Status append(basic::byte value);
    [[nodiscard]] basic::Status insert(int index, basic::byte value);
    [[nodiscard]] basic::Status remove(int index);

private:
    int capacity_;
    int size_;
    basic::array::detail::Block block_;
    basic::byte* data_;
};

class Char {
public:
    explicit Char(int capacity,
                  std::source_location at = std::source_location::current());
    explicit Char(int capacity, char fill,
                  std::source_location at = std::source_location::current());
    Char(const Char&) = delete;
    Char& operator=(const Char&) = delete;
    Char(Char&&) = delete;
    Char& operator=(Char&&) = delete;
    ~Char() { if (data_ != nullptr) basic::array::detail::pool_release(block_); }

    int size() const;
    int capacity() const;
    bool is_index(int index) const;
    char at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, char value,
             std::source_location at = std::source_location::current());
    [[nodiscard]] basic::Status append(char value);
    [[nodiscard]] basic::Status insert(int index, char value);
    [[nodiscard]] basic::Status remove(int index);

private:
    int capacity_;
    int size_;
    basic::array::detail::Block block_;
    char* data_;
};

class Bool {
public:
    explicit Bool(int capacity,
                  std::source_location at = std::source_location::current());
    explicit Bool(int capacity, bool fill,
                  std::source_location at = std::source_location::current());
    Bool(const Bool&) = delete;
    Bool& operator=(const Bool&) = delete;
    Bool(Bool&&) = delete;
    Bool& operator=(Bool&&) = delete;
    ~Bool() { if (data_ != nullptr) basic::array::detail::pool_release(block_); }

    int size() const;
    int capacity() const;
    bool is_index(int index) const;
    bool at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, bool value,
             std::source_location at = std::source_location::current());
    [[nodiscard]] basic::Status append(bool value);
    [[nodiscard]] basic::Status insert(int index, bool value);
    [[nodiscard]] basic::Status remove(int index);

private:
    int capacity_;
    int size_;
    basic::array::detail::Block block_;
    bool* data_;
};

class String {
public:
    explicit String(int capacity,
                    std::source_location at = std::source_location::current());
    explicit String(int capacity, const basic::String& fill,
                    std::source_location at = std::source_location::current());
    String(const String&) = delete;
    String& operator=(const String&) = delete;
    String(String&&) = delete;
    String& operator=(String&&) = delete;
    ~String() { if (data_ != nullptr) basic::array::detail::pool_release(block_); }

    int size() const;
    int capacity() const;
    bool is_index(int index) const;
    basic::String at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, const basic::String& value,
             std::source_location at = std::source_location::current());
    [[nodiscard]] basic::Status append(const basic::String& value);
    [[nodiscard]] basic::Status insert(int index, const basic::String& value);
    [[nodiscard]] basic::Status remove(int index);

private:
    int capacity_;
    int size_;
    basic::array::detail::Block block_;
    basic::String* data_;
};

class Float {
public:
    explicit Float(int capacity,
                   std::source_location at = std::source_location::current());
    explicit Float(int capacity, float fill,
                   std::source_location at = std::source_location::current());
    Float(const Float&) = delete;
    Float& operator=(const Float&) = delete;
    Float(Float&&) = delete;
    Float& operator=(Float&&) = delete;
    ~Float() { if (data_ != nullptr) basic::array::detail::pool_release(block_); }

    int size() const;
    int capacity() const;
    bool is_index(int index) const;
    float at(int index, std::source_location at = std::source_location::current()) const;
    void set(int index, float value,
             std::source_location at = std::source_location::current());
    [[nodiscard]] basic::Status append(float value);
    [[nodiscard]] basic::Status insert(int index, float value);
    [[nodiscard]] basic::Status remove(int index);

private:
    int capacity_;
    int size_;
    basic::array::detail::Block block_;
    float* data_;
};

}  // namespace basic::list
