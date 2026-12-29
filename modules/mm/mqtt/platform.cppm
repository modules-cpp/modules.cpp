// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <span>
#include <string_view>

export module mm.mqtt:platform;

import :status;
import :types;

export namespace mm::mqtt {

class Client {
public:
    virtual ~Client() = default;

    // Brings up whatever carries the connection, a radio on a wireless
    // board. Calling it again is harmless.
    [[nodiscard]] virtual Status initialize() { return Status::Unsupported; }

    // Joins the network if needed, resolves the broker, and waits for its
    // CONNACK, all within options.timeout_ms. Connecting while connected is
    // Busy; disconnect first.
    [[nodiscard]] virtual Status connect(const Options&) { return Status::Unsupported; }

    // Sends DISCONNECT and drops the connection; the broker then discards the
    // will. Disconnecting while disconnected is Ok.
    [[nodiscard]] virtual Status disconnect() { return Status::Unsupported; }

    // false after the broker or the network dropped the connection, which a
    // provider learns without being asked.
    [[nodiscard]] virtual Status connected(bool& value) {
        value = false;
        return Status::Unsupported;
    }

    // Queues a PUBLISH and returns without waiting for its acknowledgement.
    // Busy means the provider's outgoing queue is full; retry later.
    [[nodiscard]] virtual Status publish(std::string_view, std::span<const std::byte>,
                                         Qos, bool) {
        return Status::Unsupported;
    }

    // Wait for the broker's SUBACK or UNSUBACK. Wildcards are the broker's
    // business: the topic is sent as written.
    [[nodiscard]] virtual Status subscribe(std::string_view, Qos) {
        return Status::Unsupported;
    }
    [[nodiscard]] virtual Status unsubscribe(std::string_view) {
        return Status::Unsupported;
    }

    // Takes the oldest message received since the last call, without
    // waiting. received is false when there is none. A provider holds a
    // bounded number and drops what arrives while it is full; dropped()
    // counts those.
    [[nodiscard]] virtual Status receive(Message&, bool& received) {
        received = false;
        return Status::Unsupported;
    }
    [[nodiscard]] virtual std::size_t dropped() const { return 0; }

    // Text is the common payload, so it has its own spelling.
    [[nodiscard]] Status publish(std::string_view topic, std::string_view text,
                                 Qos qos = Qos::AtMostOnce, bool retain = false) {
        return publish(topic,
                       std::span<const std::byte>{
                           reinterpret_cast<const std::byte*>(text.data()), text.size()},
                       qos, retain);
    }
};

void set_client(Client& client);
[[nodiscard]] Client& selected_client();

}
