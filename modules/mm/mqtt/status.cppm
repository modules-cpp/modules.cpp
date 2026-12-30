// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
export module mm.mqtt:status;

export namespace mm::mqtt {

enum class Status {
    Ok,
    BadArgument,
    Unsupported,
    NotInitialized,
    NotConnected,
    Busy,
    Timeout,
    // The broker answered and said no: a CONNACK refusal or a SUBACK failure.
    Refused,
    // The network could not be joined, the broker's name did not resolve, or
    // the connection dropped.
    NetworkError,
    // A certificate, private key, or TLS handshake failed.
    TlsError,
    TransportError
};

}
