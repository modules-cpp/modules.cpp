// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
export module mm.mcp:status;

export namespace mm::mcp {

// What the module answers its caller. Protocol faults a client causes are
// not here: the server answers those on the wire as JSON-RPC errors.
enum class Status {
    Ok,
    NotFound,        // an argument the call does not carry
    WrongType,       // an argument of another JSON type
    Overflow,        // an output too small for the value
    Malformed,       // JSON the scanner refused
    BadArgument,     // a tool without a name or handler, or a bad schema
    TooMany,         // the tool table is full
    Duplicate,       // a tool name already registered
    EndOfInput,      // the console's input ended
    TransportError   // the console failed or would not take bytes
};

}
