// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// The private ABI between platform.pico.mqtt and the MQTT adapter. It exists
// because CYW43, lwIP, and lwIP's MQTT client are C and only the adapter
// includes their headers. Nothing outside platforms/pico/sdk/pico-sdk/mqtt
// declares or calls it.
//
// C includes this header directly; C++ includes mqtt-cxx.h, which wraps it in
// extern "C".

#ifndef MM_PICO_MQTT_C_H
#define MM_PICO_MQTT_C_H

#include <stddef.h>
#include <stdint.h>

// Results, numbered in mm::mqtt::Status's order. The provider maps them by
// name, never by casting.
enum {
    MM_PICO_MQTT_OK = 0,
    MM_PICO_MQTT_BAD_ARGUMENT,
    MM_PICO_MQTT_UNSUPPORTED,
    MM_PICO_MQTT_NOT_INITIALIZED,
    MM_PICO_MQTT_NOT_CONNECTED,
    MM_PICO_MQTT_BUSY,
    MM_PICO_MQTT_TIMEOUT,
    MM_PICO_MQTT_REFUSED,
    MM_PICO_MQTT_NETWORK_ERROR,
    MM_PICO_MQTT_TLS_ERROR,
    MM_PICO_MQTT_TRANSPORT_ERROR
};

// The limits mm.mqtt's types declare; the provider checks they agree.
#define MM_PICO_MQTT_MAX_TOPIC 128u
#define MM_PICO_MQTT_MAX_PAYLOAD 512u
#define MM_PICO_MQTT_MAX_WILL_PAYLOAD 255u

// A counted string: a view need not be terminated, and the adapter copies
// every one it keeps.
typedef struct {
    const char* data;
    size_t size;
} mm_pico_mqtt_text;

// Requested TLS protocol version, matching mm::mqtt::TlsVersion.
enum {
    MM_PICO_MQTT_TLS_ANY = 0,
    MM_PICO_MQTT_TLS_1_2 = 12,
    MM_PICO_MQTT_TLS_1_3 = 13
};

typedef struct {
    mm_pico_mqtt_text network;
    mm_pico_mqtt_text network_secret;
    mm_pico_mqtt_text broker;
    uint16_t port;
    mm_pico_mqtt_text client_id;
    mm_pico_mqtt_text username;
    mm_pico_mqtt_text password;
    uint16_t keep_alive_s;
    uint32_t timeout_ms;
    mm_pico_mqtt_text will_topic;          // size 0: no will
    const uint8_t* will_payload;
    size_t will_payload_size;
    uint8_t will_qos;
    uint8_t will_retain;
    uint8_t tls_enabled;
    uint8_t tls_verify;
    uint8_t tls_version;
    mm_pico_mqtt_text tls_server_name;     // size 0: use broker
    const uint8_t* tls_ca_pem;
    size_t tls_ca_pem_size;
    const uint8_t* tls_client_cert_pem;
    size_t tls_client_cert_pem_size;
    const uint8_t* tls_client_key_pem;
    size_t tls_client_key_pem_size;
} mm_pico_mqtt_options;

typedef struct {
    char topic[MM_PICO_MQTT_MAX_TOPIC];
    size_t topic_size;
    uint8_t payload[MM_PICO_MQTT_MAX_PAYLOAD];
    size_t payload_size;
    int truncated;
} mm_pico_mqtt_message;

// The station link, numbered in mm::mqtt::NetworkState's order.
enum {
    MM_PICO_MQTT_NETWORK_DOWN = 0,
    MM_PICO_MQTT_NETWORK_JOINING,
    MM_PICO_MQTT_NETWORK_NO_ADDRESS,
    MM_PICO_MQTT_NETWORK_UP,
    MM_PICO_MQTT_NETWORK_FAILED,
    MM_PICO_MQTT_NETWORK_NOT_FOUND,
    MM_PICO_MQTT_NETWORK_BAD_AUTH
};

typedef struct {
    int state;
    char name[32];          // not terminated
    size_t name_size;
    uint8_t address[4];
    int32_t rssi_dbm;
    int rssi_known;
} mm_pico_mqtt_network_info;

int mm_pico_mqtt_initialize(void);
int mm_pico_mqtt_network(mm_pico_mqtt_network_info* info);
int mm_pico_mqtt_leave(void);
int mm_pico_mqtt_connect(const mm_pico_mqtt_options* options);
int mm_pico_mqtt_disconnect(void);
int mm_pico_mqtt_connected(int* value);
int mm_pico_mqtt_publish(mm_pico_mqtt_text topic, const uint8_t* payload, size_t size,
                         uint8_t qos, uint8_t retain);
int mm_pico_mqtt_subscribe(mm_pico_mqtt_text topic, uint8_t qos, int subscribe);
int mm_pico_mqtt_receive(mm_pico_mqtt_message* message, int* received);
uint32_t mm_pico_mqtt_dropped(void);

#endif
