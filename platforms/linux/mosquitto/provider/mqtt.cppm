// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// platform.linux.mqtt: mm.mqtt on the Linux SDKs over libmosquitto, used
// without its thread. Every callback runs inside mosquitto_loop on the
// caller's thread, so the provider needs no lock: receive and connected
// service the socket, and the calls that wait -- connect, subscribe,
// unsubscribe, disconnect -- loop in short slices until their answer or
// their deadline.
module;

#include <mosquitto.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

export module platform.linux.mqtt;

import mm.mqtt;

export namespace platform::linux::mqtt_testing {

// The provider's own client, whichever client is selected.
[[nodiscard]] mm::mqtt::Client& client();

}  // namespace platform::linux::mqtt_testing

// A named, non-exported namespace, as docs/modules-c++20.mdy requires of a
// provider's objects in an interface unit.
namespace platform::linux::mqtt_provider {

using mm::mqtt::Status;
using Clock = std::chrono::steady_clock;

// Each libmosquitto loop slice waits at most this long for the socket.
constexpr int slice_ms = 10;
// How long disconnect waits for queued packets and DISCONNECT to leave.
constexpr std::chrono::milliseconds disconnect_flush{500};
// How many received messages wait for receive before new ones are dropped.
constexpr std::size_t queue_depth = 8;
// The largest PUBLISH payload this provider sends, as the Pico provider does.
constexpr std::size_t max_publish_payload = mm::mqtt::max_payload_length;

[[nodiscard]] Status from(int code) {
    switch (code) {
        case MOSQ_ERR_SUCCESS: return Status::Ok;
        case MOSQ_ERR_NOMEM: return Status::Busy;
        case MOSQ_ERR_INVAL:
        case MOSQ_ERR_PAYLOAD_SIZE:
        case MOSQ_ERR_MALFORMED_UTF8:
        case MOSQ_ERR_QOS_NOT_SUPPORTED:
        case MOSQ_ERR_OVERSIZE_PACKET: return Status::BadArgument;
        case MOSQ_ERR_NO_CONN:
        case MOSQ_ERR_CONN_LOST: return Status::NotConnected;
        case MOSQ_ERR_CONN_REFUSED:
        case MOSQ_ERR_AUTH:
        case MOSQ_ERR_ACL_DENIED: return Status::Refused;
        case MOSQ_ERR_ERRNO:
        case MOSQ_ERR_EAI:
        case MOSQ_ERR_LOOKUP: return Status::NetworkError;
        case MOSQ_ERR_TIMEOUT: return Status::Timeout;
        case MOSQ_ERR_TLS:
        case MOSQ_ERR_TLS_HANDSHAKE: return Status::TlsError;
        case MOSQ_ERR_NOT_SUPPORTED: return Status::Unsupported;
        default: return Status::TransportError;
    }
}

[[nodiscard]] int level(mm::mqtt::Qos qos) {
    switch (qos) {
        case mm::mqtt::Qos::AtMostOnce: return 0;
        case mm::mqtt::Qos::AtLeastOnce: return 1;
        case mm::mqtt::Qos::ExactlyOnce: return 2;
    }
    return -1;
}

// A topic as libmosquitto takes it: terminated, within the interface's
// limit, with no zero byte inside.
[[nodiscard]] bool topic_text(std::string_view topic, std::string& out) {
    if (topic.empty() || topic.size() > mm::mqtt::max_topic_length ||
        topic.find('\0') != std::string_view::npos)
        return false;
    out.assign(topic);
    return true;
}

struct Queued {
    std::array<char, mm::mqtt::max_topic_length> topic{};
    std::size_t topic_length = 0;
    std::array<std::byte, mm::mqtt::max_payload_length> payload{};
    std::size_t payload_length = 0;
    bool truncated = false;
};

class LinuxClient final : public mm::mqtt::Client {
public:
    LinuxClient() = default;
    LinuxClient(const LinuxClient&) = delete;
    LinuxClient& operator=(const LinuxClient&) = delete;
    LinuxClient(LinuxClient&&) = delete;
    LinuxClient& operator=(LinuxClient&&) = delete;
    ~LinuxClient() override {
        release();
        if (library_) mosquitto_lib_cleanup();
    }

    [[nodiscard]] Status initialize() override {
        if (library_) return Status::Ok;
        if (mosquitto_lib_init() != MOSQ_ERR_SUCCESS) return Status::TransportError;
        library_ = true;
        return Status::Ok;
    }

    [[nodiscard]] Status connect(const mm::mqtt::Options& options) override {
        if (!library_) return Status::NotInitialized;
        if (connected_) return Status::Busy;
        if (options.broker.empty() || options.broker.find('\0') != std::string_view::npos ||
            options.port == 0 || options.port > 65535 || options.timeout_ms == 0 ||
            options.keep_alive_s > 65535 || level(options.will.qos) < 0 ||
            options.will.payload.size() > mm::mqtt::max_will_payload_length)
            return Status::BadArgument;
        // MQTT 3.1.1 allows no password without a user name.
        if (options.username.empty() && !options.password.empty()) return Status::BadArgument;
        std::string will_topic;
        if (!options.will.topic.empty() && !topic_text(options.will.topic, will_topic))
            return Status::BadArgument;
        if (options.tls.enabled) return Status::Unsupported;

        // A fresh handle per connection, so a new client identifier applies.
        release();
        const std::string id{options.client_id};
        handle_ = mosquitto_new(id.empty() ? nullptr : id.c_str(), true, this);
        if (handle_ == nullptr) return Status::TransportError;
        (void)mosquitto_int_option(handle_, MOSQ_OPT_PROTOCOL_VERSION, MQTT_PROTOCOL_V311);
        mosquitto_connect_callback_set(handle_, &on_connect);
        mosquitto_disconnect_callback_set(handle_, &on_disconnect);
        mosquitto_message_callback_set(handle_, &on_message);
        mosquitto_subscribe_callback_set(handle_, &on_subscribe);
        mosquitto_unsubscribe_callback_set(handle_, &on_unsubscribe);
        if (!options.username.empty()) {
            const std::string user{options.username};
            const std::string pass{options.password};
            if (mosquitto_username_pw_set(handle_, user.c_str(),
                                          pass.empty() ? nullptr : pass.c_str()) !=
                MOSQ_ERR_SUCCESS)
                return Status::BadArgument;
        }
        if (!will_topic.empty()) {
            const auto status = from(mosquitto_will_set(
                handle_, will_topic.c_str(), static_cast<int>(options.will.payload.size()),
                options.will.payload.data(), level(options.will.qos), options.will.retain));
            if (status != Status::Ok) return status;
        }

        // libmosquitto takes a keep-alive of zero or at least five seconds.
        const int keep_alive = options.keep_alive_s == 0 ? 0
                               : options.keep_alive_s < 5 ? 5
                                                          : static_cast<int>(options.keep_alive_s);
        timeout_ = std::chrono::milliseconds{options.timeout_ms};
        connecting_ = true;
        connack_ = -1;
        const std::string host{options.broker};
        const auto started =
            mosquitto_connect_async(handle_, host.c_str(), static_cast<int>(options.port),
                                    keep_alive);
        if (started != MOSQ_ERR_SUCCESS) {
            connecting_ = false;
            const auto status = from(started);
            return status == Status::NotConnected ? Status::NetworkError : status;
        }
        const auto deadline = Clock::now() + timeout_;
        while (connecting_) {
            const auto looped = mosquitto_loop(handle_, slice_ms, 1);
            if (looped != MOSQ_ERR_SUCCESS && connecting_) {
                // The socket failed before CONNACK: refused port, reset, lookup.
                connecting_ = false;
                release();
                return Status::NetworkError;
            }
            if (connecting_ && Clock::now() >= deadline) {
                connecting_ = false;
                release();
                return Status::Timeout;
            }
        }
        if (connack_ == 0) return Status::Ok;
        release();
        // CONNACK return codes 1 to 5 are refusals; anything else is not.
        return connack_ >= 1 && connack_ <= 5 ? Status::Refused : Status::NetworkError;
    }

    [[nodiscard]] Status disconnect() override {
        if (!library_) return Status::NotInitialized;
        if (handle_ == nullptr) return Status::Ok;
        if (connected_ && mosquitto_disconnect(handle_) == MOSQ_ERR_SUCCESS) {
            // Let what was queued, the DISCONNECT last, reach the broker.
            const auto deadline = Clock::now() + disconnect_flush;
            while (connected_ && Clock::now() < deadline)
                if (mosquitto_loop(handle_, slice_ms, 1) != MOSQ_ERR_SUCCESS) break;
        }
        release();
        return Status::Ok;
    }

    [[nodiscard]] Status connected(bool& value) override {
        service();
        value = connected_;
        return library_ ? Status::Ok : Status::NotInitialized;
    }

    using mm::mqtt::Client::publish;

    [[nodiscard]] Status publish(std::string_view topic, std::span<const std::byte> payload,
                                 mm::mqtt::Qos qos, bool retain) override {
        std::string name;
        if (!topic_text(topic, name) || payload.size() > max_publish_payload || level(qos) < 0)
            return Status::BadArgument;
        if (!library_) return Status::NotInitialized;
        if (!connected_) return Status::NotConnected;
        const auto status =
            from(mosquitto_publish(handle_, nullptr, name.c_str(), static_cast<int>(payload.size()),
                                   payload.data(), level(qos), retain));
        // Hand the packet to the socket now rather than at the next poll.
        if (status == Status::Ok) service();
        return status;
    }

    [[nodiscard]] Status subscribe(std::string_view topic, mm::mqtt::Qos qos) override {
        std::string name;
        if (!topic_text(topic, name) || level(qos) < 0) return Status::BadArgument;
        if (!library_) return Status::NotInitialized;
        if (!connected_) return Status::NotConnected;
        int mid = 0;
        const auto status = from(mosquitto_subscribe(handle_, &mid, name.c_str(), level(qos)));
        if (status != Status::Ok) return status;
        return await(mid);
    }

    [[nodiscard]] Status unsubscribe(std::string_view topic) override {
        std::string name;
        if (!topic_text(topic, name)) return Status::BadArgument;
        if (!library_) return Status::NotInitialized;
        if (!connected_) return Status::NotConnected;
        int mid = 0;
        const auto status = from(mosquitto_unsubscribe(handle_, &mid, name.c_str()));
        if (status != Status::Ok) return status;
        return await(mid);
    }

    [[nodiscard]] Status receive(mm::mqtt::Message& message, bool& received) override {
        received = false;
        if (!library_) return Status::NotInitialized;
        service();
        if (count_ == 0) return Status::Ok;
        const auto& slot = queue_[head_];
        message.topic_length = slot.topic_length;
        std::copy_n(slot.topic.begin(), slot.topic_length, message.topic_buffer.begin());
        message.payload_length = slot.payload_length;
        std::copy_n(slot.payload.begin(), slot.payload_length, message.payload_buffer.begin());
        message.truncated = slot.truncated;
        head_ = (head_ + 1) % queue_depth;
        --count_;
        received = true;
        return Status::Ok;
    }

    [[nodiscard]] std::size_t dropped() const override { return dropped_; }

    // The host is on its network already: Up, with the address of the
    // interface the broker connection uses when there is one, and no name.
    [[nodiscard]] Status network(mm::mqtt::NetworkInfo& info) override {
        info = {};
        if (!library_) return Status::NotInitialized;
        info.state = mm::mqtt::NetworkState::Up;
        const int socket = handle_ == nullptr ? -1 : mosquitto_socket(handle_);
        sockaddr_in local{};
        socklen_t size = sizeof local;
        if (socket >= 0 && ::getsockname(socket, reinterpret_cast<sockaddr*>(&local), &size) == 0 &&
            local.sin_family == AF_INET) {
            const auto address = ntohl(local.sin_addr.s_addr);
            info.address = {static_cast<unsigned char>(address >> 24),
                            static_cast<unsigned char>(address >> 16),
                            static_cast<unsigned char>(address >> 8),
                            static_cast<unsigned char>(address)};
        }
        return Status::Ok;
    }

    // Leaving the host's network is not this program's business.
    [[nodiscard]] Status leave_network() override { return Status::Unsupported; }

private:
    static LinuxClient& self(void* object) { return *static_cast<LinuxClient*>(object); }

    static void on_connect(mosquitto*, void* object, int rc) {
        auto& client = self(object);
        client.connack_ = rc;
        client.connected_ = rc == 0;
        client.connecting_ = false;
    }

    static void on_disconnect(mosquitto*, void* object, int) {
        self(object).connected_ = false;
    }

    static void on_subscribe(mosquitto*, void* object, int mid, int count, const int* granted) {
        auto& client = self(object);
        if (mid != client.awaited_) return;
        // A granted level of 0x80 is the broker's refusal.
        client.ack_refused_ = count < 1 || granted == nullptr || granted[0] == 0x80;
        client.ack_done_ = true;
    }

    static void on_unsubscribe(mosquitto*, void* object, int mid) {
        auto& client = self(object);
        if (mid != client.awaited_) return;
        client.ack_refused_ = false;
        client.ack_done_ = true;
    }

    static void on_message(mosquitto*, void* object, const mosquitto_message* message) {
        auto& client = self(object);
        const auto topic_length = message->topic == nullptr ? 0 : std::strlen(message->topic);
        if (topic_length == 0 || topic_length > mm::mqtt::max_topic_length ||
            client.count_ == queue_depth) {
            ++client.dropped_;
            return;
        }
        auto& slot = client.queue_[(client.head_ + client.count_) % queue_depth];
        std::copy_n(message->topic, topic_length, slot.topic.begin());
        slot.topic_length = topic_length;
        const auto size = message->payloadlen < 0 ? 0u : static_cast<std::size_t>(message->payloadlen);
        slot.payload_length = std::min(size, slot.payload.size());
        slot.truncated = size > slot.payload.size();
        if (slot.payload_length != 0)
            std::memcpy(slot.payload.data(), message->payload, slot.payload_length);
        ++client.count_;
    }

    // One slice of socket work without waiting: reads what arrived, writes
    // what is queued, and keeps the connection alive. A failure here is the
    // connection lost, which on_disconnect has already recorded.
    void service() {
        if (handle_ == nullptr || !connected_) return;
        if (mosquitto_loop(handle_, 0, 1) != MOSQ_ERR_SUCCESS) connected_ = false;
    }

    [[nodiscard]] Status await(int mid) {
        awaited_ = mid;
        ack_done_ = false;
        const auto deadline = Clock::now() + timeout_;
        while (!ack_done_) {
            if (mosquitto_loop(handle_, slice_ms, 1) != MOSQ_ERR_SUCCESS || !connected_) {
                awaited_ = 0;
                connected_ = false;
                return Status::NotConnected;
            }
            if (!ack_done_ && Clock::now() >= deadline) {
                awaited_ = 0;
                return Status::Timeout;
            }
        }
        awaited_ = 0;
        return ack_refused_ ? Status::Refused : Status::Ok;
    }

    void release() {
        if (handle_ != nullptr) mosquitto_destroy(handle_);
        handle_ = nullptr;
        connected_ = false;
        connecting_ = false;
    }

    bool library_ = false;
    mosquitto* handle_ = nullptr;
    bool connecting_ = false;
    bool connected_ = false;
    int connack_ = -1;
    std::chrono::milliseconds timeout_{30000};
    int awaited_ = 0;
    bool ack_done_ = false;
    bool ack_refused_ = false;
    std::array<Queued, queue_depth> queue_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
    std::size_t dropped_ = 0;
};

LinuxClient client;

struct Register {
    Register() { mm::mqtt::set_client(client); }
};

const Register registered;

}  // namespace platform::linux::mqtt_provider

namespace platform::linux::mqtt_testing {

mm::mqtt::Client& client() { return mqtt_provider::client; }

}  // namespace platform::linux::mqtt_testing
