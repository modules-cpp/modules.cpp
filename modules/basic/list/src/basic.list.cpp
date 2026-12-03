// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

module basic.list;

import basic;
import basic.runtime;
import basic.array;

namespace basic::list {

// The shared-pool helpers, defined in list_pool.cpp (spec 20.6, plan P3-3).
void* allocate_list(int capacity, int element_bytes, int alignment_class,
                    std::source_location at,
                    basic::array::detail::Block& out_block);
void fail_index(std::source_location at);

Int::Int(int capacity, std::source_location at)
    : capacity_(capacity), size_(0),
      data_(static_cast<int*>(allocate_list(capacity, element_int, 4, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = 0;
    }
}

Int::Int(int capacity, int fill, std::source_location at)
    : capacity_(capacity), size_(capacity),
      data_(static_cast<int*>(allocate_list(capacity, element_int, 4, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = fill;
    }
}

int Int::size() const { return size_; }
int Int::capacity() const { return capacity_; }
bool Int::is_index(int index) const { return index >= 0 && index < size_; }

int Int::at(int index, std::source_location at) const {
    if (!is_index(index)) {
        fail_index(at);
    }
    return data_[index];
}

void Int::set(int index, int value, std::source_location at) {
    if (!is_index(index)) {
        fail_index(at);
    }
    data_[index] = value;
}

basic::Status Int::append(int value) {
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    data_[size_] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Int::insert(int index, int value) {
    if (index < 0 || index > size_) {
        return basic::Status{basic::StatusCode::range};
    }
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    for (int i = size_; i > index; --i) {
        data_[i] = data_[i - 1];
    }
    data_[index] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Int::remove(int index) {
    if (index < 0 || index >= size_) {
        return basic::Status{basic::StatusCode::range};
    }
    for (int i = index; i + 1 < size_; ++i) {
        data_[i] = data_[i + 1];
    }
    --size_;
    return basic::Status{};
}

Byte::Byte(int capacity, std::source_location at)
    : capacity_(capacity), size_(0),
      data_(static_cast<basic::byte*>(allocate_list(capacity, element_byte, 1, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = basic::byte{0};
    }
}

Byte::Byte(int capacity, basic::byte fill, std::source_location at)
    : capacity_(capacity), size_(capacity),
      data_(static_cast<basic::byte*>(allocate_list(capacity, element_byte, 1, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = fill;
    }
}

int Byte::size() const { return size_; }
int Byte::capacity() const { return capacity_; }
bool Byte::is_index(int index) const { return index >= 0 && index < size_; }

basic::byte Byte::at(int index, std::source_location at) const {
    if (!is_index(index)) {
        fail_index(at);
    }
    return data_[index];
}

void Byte::set(int index, basic::byte value, std::source_location at) {
    if (!is_index(index)) {
        fail_index(at);
    }
    data_[index] = value;
}

basic::Status Byte::append(basic::byte value) {
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    data_[size_] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Byte::insert(int index, basic::byte value) {
    if (index < 0 || index > size_) {
        return basic::Status{basic::StatusCode::range};
    }
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    for (int i = size_; i > index; --i) {
        data_[i] = data_[i - 1];
    }
    data_[index] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Byte::remove(int index) {
    if (index < 0 || index >= size_) {
        return basic::Status{basic::StatusCode::range};
    }
    for (int i = index; i + 1 < size_; ++i) {
        data_[i] = data_[i + 1];
    }
    --size_;
    return basic::Status{};
}

Char::Char(int capacity, std::source_location at)
    : capacity_(capacity), size_(0),
      data_(static_cast<char*>(allocate_list(capacity, element_char, 1, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = '\0';
    }
}

Char::Char(int capacity, char fill, std::source_location at)
    : capacity_(capacity), size_(capacity),
      data_(static_cast<char*>(allocate_list(capacity, element_char, 1, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = fill;
    }
}

int Char::size() const { return size_; }
int Char::capacity() const { return capacity_; }
bool Char::is_index(int index) const { return index >= 0 && index < size_; }

char Char::at(int index, std::source_location at) const {
    if (!is_index(index)) {
        fail_index(at);
    }
    return data_[index];
}

void Char::set(int index, char value, std::source_location at) {
    if (!is_index(index)) {
        fail_index(at);
    }
    data_[index] = value;
}

basic::Status Char::append(char value) {
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    data_[size_] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Char::insert(int index, char value) {
    if (index < 0 || index > size_) {
        return basic::Status{basic::StatusCode::range};
    }
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    for (int i = size_; i > index; --i) {
        data_[i] = data_[i - 1];
    }
    data_[index] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Char::remove(int index) {
    if (index < 0 || index >= size_) {
        return basic::Status{basic::StatusCode::range};
    }
    for (int i = index; i + 1 < size_; ++i) {
        data_[i] = data_[i + 1];
    }
    --size_;
    return basic::Status{};
}

Bool::Bool(int capacity, std::source_location at)
    : capacity_(capacity), size_(0),
      data_(static_cast<bool*>(allocate_list(capacity, element_bool, 1, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = false;
    }
}

Bool::Bool(int capacity, bool fill, std::source_location at)
    : capacity_(capacity), size_(capacity),
      data_(static_cast<bool*>(allocate_list(capacity, element_bool, 1, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = fill;
    }
}

int Bool::size() const { return size_; }
int Bool::capacity() const { return capacity_; }
bool Bool::is_index(int index) const { return index >= 0 && index < size_; }

bool Bool::at(int index, std::source_location at) const {
    if (!is_index(index)) {
        fail_index(at);
    }
    return data_[index];
}

void Bool::set(int index, bool value, std::source_location at) {
    if (!is_index(index)) {
        fail_index(at);
    }
    data_[index] = value;
}

basic::Status Bool::append(bool value) {
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    data_[size_] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Bool::insert(int index, bool value) {
    if (index < 0 || index > size_) {
        return basic::Status{basic::StatusCode::range};
    }
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    for (int i = size_; i > index; --i) {
        data_[i] = data_[i - 1];
    }
    data_[index] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Bool::remove(int index) {
    if (index < 0 || index >= size_) {
        return basic::Status{basic::StatusCode::range};
    }
    for (int i = index; i + 1 < size_; ++i) {
        data_[i] = data_[i + 1];
    }
    --size_;
    return basic::Status{};
}

String::String(int capacity, std::source_location at)
    : capacity_(capacity), size_(0),
      data_(static_cast<basic::String*>(allocate_list(capacity, element_string, 4, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = basic::String{};
    }
}

String::String(int capacity, const basic::String& fill, std::source_location at)
    : capacity_(capacity), size_(capacity),
      data_(static_cast<basic::String*>(allocate_list(capacity, element_string, 4, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = fill;
    }
}

int String::size() const { return size_; }
int String::capacity() const { return capacity_; }
bool String::is_index(int index) const { return index >= 0 && index < size_; }

basic::String String::at(int index, std::source_location at) const {
    if (!is_index(index)) {
        fail_index(at);
    }
    return data_[index];
}

void String::set(int index, const basic::String& value, std::source_location at) {
    if (!is_index(index)) {
        fail_index(at);
    }
    data_[index] = value;
}

basic::Status String::append(const basic::String& value) {
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    data_[size_] = value;
    ++size_;
    return basic::Status{};
}

basic::Status String::insert(int index, const basic::String& value) {
    if (index < 0 || index > size_) {
        return basic::Status{basic::StatusCode::range};
    }
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    for (int i = size_; i > index; --i) {
        data_[i] = data_[i - 1];
    }
    data_[index] = value;
    ++size_;
    return basic::Status{};
}

basic::Status String::remove(int index) {
    if (index < 0 || index >= size_) {
        return basic::Status{basic::StatusCode::range};
    }
    for (int i = index; i + 1 < size_; ++i) {
        data_[i] = data_[i + 1];
    }
    --size_;
    return basic::Status{};
}

Float::Float(int capacity, std::source_location at)
    : capacity_(capacity), size_(0),
      data_(static_cast<float*>(allocate_list(capacity, element_float, 4, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = 0.0f;
    }
}

Float::Float(int capacity, float fill, std::source_location at)
    : capacity_(capacity), size_(capacity),
      data_(static_cast<float*>(allocate_list(capacity, element_float, 4, at, block_))) {
    for (int i = 0; i < capacity_; ++i) {
        data_[i] = fill;
    }
}

int Float::size() const { return size_; }
int Float::capacity() const { return capacity_; }
bool Float::is_index(int index) const { return index >= 0 && index < size_; }

float Float::at(int index, std::source_location at) const {
    if (!is_index(index)) {
        fail_index(at);
    }
    return data_[index];
}

void Float::set(int index, float value, std::source_location at) {
    if (!is_index(index)) {
        fail_index(at);
    }
    data_[index] = value;
}

basic::Status Float::append(float value) {
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    data_[size_] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Float::insert(int index, float value) {
    if (index < 0 || index > size_) {
        return basic::Status{basic::StatusCode::range};
    }
    if (size_ == capacity_) {
        return basic::Status{basic::StatusCode::capacity};
    }
    for (int i = size_; i > index; --i) {
        data_[i] = data_[i - 1];
    }
    data_[index] = value;
    ++size_;
    return basic::Status{};
}

basic::Status Float::remove(int index) {
    if (index < 0 || index >= size_) {
        return basic::Status{basic::StatusCode::range};
    }
    for (int i = index; i + 1 < size_; ++i) {
        data_[i] = data_[i + 1];
    }
    --size_;
    return basic::Status{};
}

}  // namespace basic::list
