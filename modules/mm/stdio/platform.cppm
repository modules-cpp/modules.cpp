// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <cstdint>
#include <span>

export module mm.stdio:platform;

import :status;

export namespace mm::stdio {

class Console {
public:
    virtual ~Console() = default;

    [[nodiscard]] virtual Status initialize() { return Status::Unsupported; }

    // written may be less than the span, and is written only when the call
    // answers Ok. A console with nowhere to put bytes reports what it accepted
    // rather than blocking until it can or claiming a delivery it did not make.
    [[nodiscard]] virtual Status write(std::span<const std::byte>, std::size_t&) {
        return Status::Unsupported;
    }

    // count zero is Ok: nothing waiting is an answer, not a failure.
    // EndOfInput when a read asking for at least one byte finds the input
    // ended -- every byte that arrived before the end has been delivered --
    // and on every read after that. count changes only on Ok. A read into
    // an empty span asks for nothing, answers Ok with count zero, and never
    // establishes the end.
    [[nodiscard]] virtual Status read(std::span<std::byte>, std::size_t&) {
        return Status::Unsupported;
    }

    // Waits at most timeout_ms for a read to have something to report:
    // bytes, the end of input, or a failure. Ok means the next read will not
    // be an idle one; Timeout means nothing came. A console that cannot wait
    // answers Unsupported, and its caller falls back to polling read.
    [[nodiscard]] virtual Status wait_readable(std::uint32_t /*timeout_ms*/) {
        return Status::Unsupported;
    }

    [[nodiscard]] virtual Status flush() { return Status::Unsupported; }

    // Whether anything is listening. A console that cannot tell answers
    // Unsupported rather than guessing true, because a caller that polls this
    // before writing would then wait forever on a guess.
    [[nodiscard]] virtual Status connected(bool&) { return Status::Unsupported; }
};

void set_console(Console& console);
[[nodiscard]] Console& selected_console();

}
