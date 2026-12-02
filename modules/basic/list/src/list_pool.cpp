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

// The list share of the shared pool (spec 24.6, plan P3-3): the bump, the
// live stack, and the LIFO release are `basic.array`'s, and the only thing
// this module adds is the share it allocates in (`pool_list_region`, never
// the array share) and the element byte size it multiplies the capacity by
// — the pinned `list_elem_*` row and never an enumerator.
void* allocate_list(int capacity, int element_bytes, int alignment_class,
                    std::source_location at) {
    if (capacity < 1 || capacity > list_max_length) {
        basic::runtime::fail("list capacity out of range", at.file_name(),
                             static_cast<int>(at.line()), static_cast<int>(at.column()));
    }
    const int bytes = capacity * element_bytes;
    return basic::array::detail::pool_allocate(
        bytes, alignment_class, basic::array::detail::pool_list_region,
        at.file_name(), static_cast<int>(at.line()), static_cast<int>(at.column()));
}

void fail_index(std::source_location at) {
    basic::runtime::fail("list index out of range", at.file_name(),
                         static_cast<int>(at.line()), static_cast<int>(at.column()));
}

namespace detail {

// The release the splices call (spec 24.6, plan P3-3): the pool and its live
// stack are `basic.array`'s, and this is the name a program that imported
// `basic.list` and not `basic.array` can reach.
void leave_scope(int count) {
    basic::array::detail::leave_scope(count);
}

}  // namespace detail

}  // namespace basic::list
