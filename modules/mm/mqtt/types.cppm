// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

export module mm.mqtt:types;

export namespace mm::mqtt {

// The limits every provider honours, so that one Message fits a fixed buffer
// and an application can size its own text without asking the provider.
inline constexpr std::size_t max_topic_length = 128;
inline constexpr std::size_t max_payload_length = 512;
inline constexpr std::size_t max_will_payload_length = 255;

enum class Qos { AtMostOnce, AtLeastOnce, ExactlyOnce };

// A last will, sent by the broker if this client vanishes without
// disconnecting. An empty topic means no will.
struct Will {
    std::string_view topic{};
    std::span<const std::byte> payload{};
    Qos qos = Qos::AtMostOnce;
    bool retain = false;
};

enum class TlsVersion { Any, Tls1_2, Tls1_3 };

// TLS configuration for connect. Ignored while enabled is false.
struct Tls {
    bool enabled = false;
    std::span<const std::byte> ca_pem{};          // empty: OS store (Linux) / refuse (Pico)
    std::span<const std::byte> client_cert_pem{}; // optional mTLS
    std::span<const std::byte> client_key_pem{};  // optional mTLS
    std::string_view server_name{};               // SNI + hostname check; default = broker
    bool verify = true;                           // false = insecure, for testing
    TlsVersion version = TlsVersion::Any;         // Any (1.2+), Tls1_2, or Tls1_3
};

// Everything connect needs. Views must stay valid only for the call: a
// provider copies what it keeps.
//
// network and network_secret name the network to join first, a Wi-Fi SSID
// and passphrase on a wireless board. A provider whose host is already on a
// network ignores them; one that must join a network refuses an empty name
// with BadArgument. An empty secret joins an open network.
struct Options {
    std::string_view network{};
    std::string_view network_secret{};
    std::string_view broker{};            // host name or dotted IPv4 address
    unsigned int port = 1883;
    std::string_view client_id{};
    std::string_view username{};          // empty: no user name
    std::string_view password{};          // empty: no password
    unsigned int keep_alive_s = 60;
    unsigned int timeout_ms = 30000;      // bounds each blocking call
    Will will{};
    Tls tls{};
};

// The network a provider joins to reach the broker, as far as it can tell.
// Down: not joined. Joining: association or authentication in progress.
// NoAddress: joined, waiting for DHCP. Up: joined with an address. Failed,
// NotFound, and BadAuth: the last join failed, found no such network, or
// was refused its passphrase.
enum class NetworkState { Down, Joining, NoAddress, Up, Failed, NotFound, BadAuth };

struct NetworkInfo {
    NetworkState state = NetworkState::Down;
    // The network this client last joined; empty when it joined none.
    std::array<char, 32> name_buffer{};
    std::size_t name_length = 0;
    // The IPv4 address, meaningful when state is Up.
    std::array<unsigned char, 4> address{};
    // Signal strength, when the radio reports it.
    int rssi_dbm = 0;
    bool rssi_known = false;

    [[nodiscard]] std::string_view name() const { return {name_buffer.data(), name_length}; }
};

// One received PUBLISH. truncated says the payload was longer than
// max_payload_length and only its head is here. A message whose topic is
// longer than max_topic_length is not delivered; the provider counts it as
// dropped. Whether the broker sent it as retained is not reported, because
// not every client library tells.
struct Message {
    std::array<char, max_topic_length> topic_buffer{};
    std::size_t topic_length = 0;
    std::array<std::byte, max_payload_length> payload_buffer{};
    std::size_t payload_length = 0;
    bool truncated = false;

    [[nodiscard]] std::string_view topic() const {
        return {topic_buffer.data(), topic_length};
    }
    [[nodiscard]] std::span<const std::byte> payload() const {
        return {payload_buffer.data(), payload_length};
    }
    [[nodiscard]] std::string_view text() const {
        return {reinterpret_cast<const char*>(payload_buffer.data()), payload_length};
    }
};

}
