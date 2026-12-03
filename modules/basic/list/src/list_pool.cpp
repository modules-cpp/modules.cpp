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

// The list share of the shared pool (spec 20.6, plan P3-3): the bump is
// `basic.array`'s, and the only thing this module adds is the share it
// allocates in (`pool_list_region`, never the array share) and the element
// byte size it multiplies the capacity by — the pinned `element_*` row and
// never an enumerator.
void* allocate_list(int capacity, int element_bytes, int alignment_class,
                    std::source_location at,
                    basic::array::detail::Block& out_block) {
    if (capacity < 1 || capacity > max_length) {
        basic::runtime::fail("list capacity out of range", at.file_name(),
                             static_cast<int>(at.line()), static_cast<int>(at.column()));
    }
    // Spec 19.4 / 20.6: the charge is computed exactly, never in a narrower int.
    const long long charge = static_cast<long long>(capacity) * element_bytes;
    if (charge > static_cast<long long>(storage_bytes)) {
        basic::runtime::fail("list storage exhausted", at.file_name(),
                             static_cast<int>(at.line()), static_cast<int>(at.column()));
    }
    const int bytes = static_cast<int>(charge);
    return basic::array::detail::pool_allocate(
        bytes, alignment_class, basic::array::detail::pool_list_region,
        at.file_name(), static_cast<int>(at.line()), static_cast<int>(at.column()),
        out_block);
}

void fail_index(std::source_location at) {
    basic::runtime::fail("list index out of range", at.file_name(),
                         static_cast<int>(at.line()), static_cast<int>(at.column()));
}

namespace detail {

// The release the splices call (spec 20.6, plan P3-3): the pool is
// `basic.array`'s, and this is the name a program that imported `basic.list`
// and not `basic.array` can reach.  Resources release their own storage in
// their destructors, so the call is a no-op by design.
void leave_scope(int count) {
    basic::array::detail::leave_scope(count);
}

}  // namespace detail

}  // namespace basic::list
