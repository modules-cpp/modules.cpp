// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include "../mqtt-cxx.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

export module platform.pico.mqtt;

import mm.mqtt;

// A named, non-exported namespace, as docs/modules-c++20.mdy requires of a
// provider's objects in an interface unit.
namespace platform::pico::mqtt_provider {

static_assert(mm::mqtt::max_topic_length == MM_PICO_MQTT_MAX_TOPIC);
static_assert(mm::mqtt::max_payload_length == MM_PICO_MQTT_MAX_PAYLOAD);
static_assert(mm::mqtt::max_will_payload_length == MM_PICO_MQTT_MAX_WILL_PAYLOAD);

// Results cross the C boundary as the adapter's integers, numbered as
// mm::mqtt::Status is; they are mapped by name, never cast.
[[nodiscard]] mm::mqtt::Status from(int code) {
    using mm::mqtt::Status;
    switch (code) {
        case MM_PICO_MQTT_OK: return Status::Ok;
        case MM_PICO_MQTT_BAD_ARGUMENT: return Status::BadArgument;
        case MM_PICO_MQTT_UNSUPPORTED: return Status::Unsupported;
        case MM_PICO_MQTT_NOT_INITIALIZED: return Status::NotInitialized;
        case MM_PICO_MQTT_NOT_CONNECTED: return Status::NotConnected;
        case MM_PICO_MQTT_BUSY: return Status::Busy;
        case MM_PICO_MQTT_TIMEOUT: return Status::Timeout;
        case MM_PICO_MQTT_REFUSED: return Status::Refused;
        case MM_PICO_MQTT_NETWORK_ERROR: return Status::NetworkError;
        case MM_PICO_MQTT_TLS_ERROR: return Status::TlsError;
        default: return Status::TransportError;
    }
}

[[nodiscard]] mm_pico_mqtt_text text(std::string_view view) {
    return {view.data(), view.size()};
}

[[nodiscard]] std::uint8_t qos(mm::mqtt::Qos value) {
    switch (value) {
        case mm::mqtt::Qos::AtMostOnce: return 0;
        case mm::mqtt::Qos::AtLeastOnce: return 1;
        case mm::mqtt::Qos::ExactlyOnce: return 2;
    }
    return 3;  // refused by the adapter as a bad argument
}

[[nodiscard]] std::uint8_t tls_version(mm::mqtt::TlsVersion value) {
    switch (value) {
        case mm::mqtt::TlsVersion::Any: return MM_PICO_MQTT_TLS_ANY;
        case mm::mqtt::TlsVersion::Tls1_2: return MM_PICO_MQTT_TLS_1_2;
        case mm::mqtt::TlsVersion::Tls1_3: return MM_PICO_MQTT_TLS_1_3;
    }
    return 0xffu;  // refused by the adapter as a bad argument
}

class PicoClient final : public mm::mqtt::Client {
public:
    [[nodiscard]] mm::mqtt::Status initialize() override {
        return from(mm_pico_mqtt_initialize());
    }

    [[nodiscard]] mm::mqtt::Status connect(const mm::mqtt::Options& options) override {
        if (options.port > 0xffffu || options.keep_alive_s > 0xffffu)
            return mm::mqtt::Status::BadArgument;
        mm_pico_mqtt_options record{};
        record.network = text(options.network);
        record.network_secret = text(options.network_secret);
        record.broker = text(options.broker);
        record.port = static_cast<std::uint16_t>(options.port);
        record.client_id = text(options.client_id);
        record.username = text(options.username);
        record.password = text(options.password);
        record.keep_alive_s = static_cast<std::uint16_t>(options.keep_alive_s);
        record.timeout_ms = options.timeout_ms;
        record.will_topic = text(options.will.topic);
        record.will_payload = reinterpret_cast<const std::uint8_t*>(options.will.payload.data());
        record.will_payload_size = options.will.payload.size();
        record.will_qos = qos(options.will.qos);
        record.will_retain = options.will.retain ? 1 : 0;
        record.tls_enabled = options.tls.enabled ? 1 : 0;
        record.tls_verify = options.tls.verify ? 1 : 0;
        record.tls_version = tls_version(options.tls.version);
        record.tls_server_name = text(options.tls.server_name);
        record.tls_ca_pem = reinterpret_cast<const std::uint8_t*>(options.tls.ca_pem.data());
        record.tls_ca_pem_size = options.tls.ca_pem.size();
        record.tls_client_cert_pem =
            reinterpret_cast<const std::uint8_t*>(options.tls.client_cert_pem.data());
        record.tls_client_cert_pem_size = options.tls.client_cert_pem.size();
        record.tls_client_key_pem =
            reinterpret_cast<const std::uint8_t*>(options.tls.client_key_pem.data());
        record.tls_client_key_pem_size = options.tls.client_key_pem.size();
        return from(mm_pico_mqtt_connect(&record));
    }

    [[nodiscard]] mm::mqtt::Status disconnect() override {
        return from(mm_pico_mqtt_disconnect());
    }

    [[nodiscard]] mm::mqtt::Status connected(bool& value) override {
        int raw = 0;
        const auto status = from(mm_pico_mqtt_connected(&raw));
        value = raw != 0;
        return status;
    }

    using mm::mqtt::Client::publish;

    [[nodiscard]] mm::mqtt::Status publish(std::string_view topic,
                                           std::span<const std::byte> payload,
                                           mm::mqtt::Qos level, bool retain) override {
        return from(mm_pico_mqtt_publish(
            text(topic), reinterpret_cast<const std::uint8_t*>(payload.data()), payload.size(),
            qos(level), retain ? 1 : 0));
    }

    [[nodiscard]] mm::mqtt::Status subscribe(std::string_view topic,
                                             mm::mqtt::Qos level) override {
        return from(mm_pico_mqtt_subscribe(text(topic), qos(level), 1));
    }

    [[nodiscard]] mm::mqtt::Status unsubscribe(std::string_view topic) override {
        return from(mm_pico_mqtt_subscribe(text(topic), 0, 0));
    }

    [[nodiscard]] mm::mqtt::Status receive(mm::mqtt::Message& message,
                                           bool& received) override {
        int raw = 0;
        const auto status = from(mm_pico_mqtt_receive(&incoming, &raw));
        received = raw != 0;
        if (status != mm::mqtt::Status::Ok || !received) return status;
        message.topic_length = std::min(incoming.topic_size, message.topic_buffer.size());
        std::copy_n(incoming.topic, message.topic_length, message.topic_buffer.begin());
        message.payload_length =
            std::min(incoming.payload_size, message.payload_buffer.size());
        std::copy_n(reinterpret_cast<const std::byte*>(incoming.payload),
                    message.payload_length, message.payload_buffer.begin());
        message.truncated = incoming.truncated != 0;
        return status;
    }

    [[nodiscard]] std::size_t dropped() const override { return mm_pico_mqtt_dropped(); }

    [[nodiscard]] mm::mqtt::Status network(mm::mqtt::NetworkInfo& info) override {
        mm_pico_mqtt_network_info raw{};
        const auto status = from(mm_pico_mqtt_network(&raw));
        info = {};
        if (status != mm::mqtt::Status::Ok) return status;
        using mm::mqtt::NetworkState;
        switch (raw.state) {
            case MM_PICO_MQTT_NETWORK_JOINING: info.state = NetworkState::Joining; break;
            case MM_PICO_MQTT_NETWORK_NO_ADDRESS: info.state = NetworkState::NoAddress; break;
            case MM_PICO_MQTT_NETWORK_UP: info.state = NetworkState::Up; break;
            case MM_PICO_MQTT_NETWORK_FAILED: info.state = NetworkState::Failed; break;
            case MM_PICO_MQTT_NETWORK_NOT_FOUND: info.state = NetworkState::NotFound; break;
            case MM_PICO_MQTT_NETWORK_BAD_AUTH: info.state = NetworkState::BadAuth; break;
            default: info.state = NetworkState::Down; break;
        }
        info.name_length = std::min(raw.name_size, info.name_buffer.size());
        std::copy_n(raw.name, info.name_length, info.name_buffer.begin());
        std::copy_n(raw.address, 4, info.address.begin());
        info.rssi_dbm = raw.rssi_dbm;
        info.rssi_known = raw.rssi_known != 0;
        return status;
    }

    [[nodiscard]] mm::mqtt::Status leave_network() override {
        return from(mm_pico_mqtt_leave());
    }

private:
    // The adapter's message record, kept here rather than on the stack: it
    // is as large as a Message.
    mm_pico_mqtt_message incoming{};
};

PicoClient client;

struct Register {
    Register() { mm::mqtt::set_client(client); }
};

const Register registered;

}  // namespace platform::pico::mqtt_provider
