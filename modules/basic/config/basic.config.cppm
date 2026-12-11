// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
export module basic.config;

// The target configuration (spec 24.3) as one module.
//
// Every basic module reads its limits, statuses, and modes from here, so a
// target changes one file.  The values are the host target's.  The checker
// and the build must read the same values; until the build generates this
// module from a target configuration file, this file is that configuration.
// It imports nothing and every value is a constant, constant-initialized as
// spec 1.7 requires of module constants.

export namespace basic::config {

// Spec 1.4: the conformance level, 1 (integer only) or 2 (with basic.math).
constexpr int level = 2;

// Spec 16: the termination mode.
constexpr int termination_reporting = 0;
constexpr int termination_trap = 1;
constexpr int termination_mode = termination_reporting;

// Spec 16.3: the two statuses, 1 to 255 and distinct.
constexpr int runtime_error_status = 70;
constexpr int output_error_status = 74;

// Spec 17.2: the stored length of a basic::String, in code units.
constexpr int string_capacity = 1024;

// Spec 19 and 24.3: arrays.
constexpr int array_max_length = 65536;
constexpr int array_storage_bytes = 262144;
constexpr int array_elem_int = 4;
constexpr int array_elem_byte = 1;
constexpr int array_elem_char = 1;
constexpr int array_elem_bool = 1;
constexpr int array_elem_float = 4;
constexpr int array_elem_string = 1028;

// Spec 20 and 24.3: lists.
constexpr int list_max_length = 65536;
constexpr int list_storage_bytes = 262144;
constexpr int list_elem_int = 4;
constexpr int list_elem_byte = 1;
constexpr int list_elem_char = 1;
constexpr int list_elem_bool = 1;
constexpr int list_elem_float = 4;
constexpr int list_elem_string = 1028;

// Spec 19.4: the pool accounting contract.  The charge for one object of
// element class C and length n is round_up(pool_object_overhead_bytes +
// n * array_elem_C, pool_alignment).  The host target charges no per-object
// overhead, so the value is 0; the runtime currently charges n * elem,
// which is exactly the overhead-0 case.  The loader (spec 24.3) rejects a
// configuration that understates what the runtime actually uses.
constexpr int pool_alignment = 4;
constexpr int pool_object_overhead_bytes = 0;

// Spec 22: files.
constexpr int files_max_path_length = 255;
constexpr int files_max_line_length = 1024;
constexpr int files_max_open = 8;

// Spec 23: time.
constexpr int time_max_delay_ms = 1000;
constexpr int time_max_wait_ms = 1000;

// basic.stdio: how long one read of `in` waits for input, on a console that
// can wait, before it reports timeout. 0 never waits.
constexpr int stdio_input_wait_ms = 1000;

// The configuration-load checks of spec 24.3 that a constant can carry.
static_assert(level == 1 || level == 2, "level is 1 or 2");
static_assert(termination_mode == termination_reporting ||
                  termination_mode == termination_trap,
              "termination_mode is reporting or trap");
static_assert(runtime_error_status >= 1 && runtime_error_status <= 255,
              "runtime_error_status is 1 to 255");
static_assert(output_error_status >= 1 && output_error_status <= 255,
              "output_error_status is 1 to 255");
static_assert(runtime_error_status != output_error_status,
              "the two error statuses differ");
static_assert(string_capacity >= 1 && string_capacity <= 1048576,
              "string_capacity is 1 to 1048576");
static_assert(array_max_length >= 1 && array_max_length <= 1048576, "array_max_length range");
static_assert(list_max_length >= 1 && list_max_length <= 1048576, "list_max_length range");
static_assert(pool_alignment >= 1 && pool_alignment <= 4096 &&
                  (pool_alignment & (pool_alignment - 1)) == 0,
              "pool_alignment is a power of two, 1 to 4096");
static_assert(array_storage_bytes % pool_alignment == 0,
              "array_storage_bytes is a multiple of pool_alignment");
static_assert(list_storage_bytes % pool_alignment == 0,
              "list_storage_bytes is a multiple of pool_alignment");
static_assert(array_elem_string >= string_capacity + 4 &&
                  list_elem_string >= string_capacity + 4,
              "a String element covers its capacity and length field");
static_assert(files_max_open >= 1 && files_max_open <= 4096, "files_max_open range");
static_assert(time_max_delay_ms >= 1 && time_max_delay_ms <= 60000, "time_max_delay_ms range");
static_assert(time_max_wait_ms >= 1 && time_max_wait_ms <= 60000, "time_max_wait_ms range");
static_assert(stdio_input_wait_ms >= 0 && stdio_input_wait_ms <= 60000,
              "stdio_input_wait_ms range");

}  // namespace basic::config
