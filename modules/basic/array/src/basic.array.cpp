// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <source_location>

module basic.array;

import basic;
import basic.runtime;

namespace basic::array {
namespace {

void* allocate_array(int length, int element_bytes, int alignment_class,
                     std::source_location at, detail::Block& out_block) {
    if (length < 1 || length > max_length) {
        basic::runtime::fail("array length out of range", at.file_name(),
                             static_cast<int>(at.line()), static_cast<int>(at.column()));
    }
    // Spec 19.4: the charge is computed exactly, never in a narrower int.
    const long long charge = static_cast<long long>(length) * element_bytes;
    if (charge > static_cast<long long>(storage_bytes)) {
        basic::runtime::fail("array storage exhausted", at.file_name(),
                             static_cast<int>(at.line()), static_cast<int>(at.column()));
    }
    const int bytes = static_cast<int>(charge);
    return detail::pool_allocate(bytes, alignment_class, detail::pool_array_region,
                                 at.file_name(), static_cast<int>(at.line()),
                                 static_cast<int>(at.column()), out_block);
}

void fail_index(std::source_location at) {
    basic::runtime::fail("array index out of range", at.file_name(),
                         static_cast<int>(at.line()), static_cast<int>(at.column()));
}

}  // namespace

Int::Int(int length, int fill, std::source_location at)
    : length_(length),
      data_(static_cast<int*>(allocate_array(length, element_int, 4, at, block_))) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = fill;
    }
}

int Int::length() const { return length_; }

bool Int::is_index(int index) const { return index >= 0 && index < length_; }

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

void Int::fill(int value) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = value;
    }
}

Byte::Byte(int length, basic::byte fill, std::source_location at)
    : length_(length),
      data_(static_cast<basic::byte*>(allocate_array(length, element_byte, 1, at, block_))) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = fill;
    }
}

int Byte::length() const { return length_; }

bool Byte::is_index(int index) const { return index >= 0 && index < length_; }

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

void Byte::fill(basic::byte value) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = value;
    }
}

Char::Char(int length, char fill, std::source_location at)
    : length_(length),
      data_(static_cast<char*>(allocate_array(length, element_char, 1, at, block_))) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = fill;
    }
}

int Char::length() const { return length_; }

bool Char::is_index(int index) const { return index >= 0 && index < length_; }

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

void Char::fill(char value) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = value;
    }
}

Bool::Bool(int length, bool fill, std::source_location at)
    : length_(length),
      data_(static_cast<bool*>(allocate_array(length, element_bool, 1, at, block_))) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = fill;
    }
}

int Bool::length() const { return length_; }

bool Bool::is_index(int index) const { return index >= 0 && index < length_; }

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

void Bool::fill(bool value) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = value;
    }
}

String::String(int length, const basic::String& fill, std::source_location at)
    : length_(length),
      data_(static_cast<basic::String*>(allocate_array(length, element_string, 4, at, block_))) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = fill;
    }
}

int String::length() const { return length_; }

bool String::is_index(int index) const { return index >= 0 && index < length_; }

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

void String::fill(const basic::String& value) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = value;
    }
}

Float::Float(int length, float fill, std::source_location at)
    : length_(length),
      data_(static_cast<float*>(allocate_array(length, element_float, 4, at, block_))) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = fill;
    }
}

int Float::length() const { return length_; }

bool Float::is_index(int index) const { return index >= 0 && index < length_; }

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

void Float::fill(float value) {
    for (int i = 0; i < length_; ++i) {
        data_[i] = value;
    }
}

}  // namespace basic::array
