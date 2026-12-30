// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// The MQTT adapter: mm.mqtt's operations over the CYW43 radio, lwIP, and
// lwIP's MQTT client, compiled only by the Pico SDK bridge and only into a
// program that links platform.pico.mqtt.
//
// The radio runs the thread-safe background architecture, so lwIP and every
// callback below run from the async context's interrupt, and the caller's
// thread enters lwIP only between cyw43_arch_lwip_begin and _end. Each
// blocking operation sleeps in the caller's thread while a callback sets the
// field it waits on; those fields are volatile for that reason. A callback
// that arrives after its waiter gave up is recognised by a generation number
// passed as its argument and ignored.

#include "mqtt-c.h"

#include "lwip/apps/mqtt.h"
#include "lwip/dns.h"
#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "pico/cyw43_arch.h"
#include "pico/error.h"
#include "pico/time.h"
#include <string.h>

// How many received messages wait for receive before new ones are dropped.
#define MM_PICO_MQTT_QUEUE 4u

// Credentials and identities lwIP keeps pointers to while connected, each
// with room for its terminator. Wi-Fi limits are 802.11's: a 32-byte SSID and
// a WPA2 passphrase of at most 63 characters.
#define MM_PICO_MQTT_MAX_NETWORK 32u
#define MM_PICO_MQTT_MAX_SECRET 63u
#define MM_PICO_MQTT_MAX_BROKER 128u
#define MM_PICO_MQTT_MAX_IDENTITY 64u

static struct {
    int initialized;
    mqtt_client_t* client;
    // The network this adapter joined, terminated; empty when none.
    char network[MM_PICO_MQTT_MAX_NETWORK + 1];
    uint32_t timeout_ms;

    char client_id[MM_PICO_MQTT_MAX_IDENTITY + 1];
    char username[MM_PICO_MQTT_MAX_IDENTITY + 1];
    char password[MM_PICO_MQTT_MAX_IDENTITY + 1];
    char will_topic[MM_PICO_MQTT_MAX_TOPIC + 1];
    uint8_t will_payload[MM_PICO_MQTT_MAX_WILL_PAYLOAD + 1];
    struct mqtt_connect_client_info_t info;

    volatile int connecting;
    volatile int connect_status;
    volatile int connected;

    volatile uint32_t dns_generation;
    volatile int dns_done;
    volatile int dns_found;
    ip_addr_t broker_address;

    volatile uint32_t request_generation;
    volatile int request_done;
    volatile int request_error;

    // Received messages, a ring of slots. The slot after the last queued
    // one fills while a PUBLISH arrives and is queued when its last fragment
    // does; receive never sees it before then.
    mm_pico_mqtt_message queue[MM_PICO_MQTT_QUEUE];
    unsigned int head;
    unsigned int count;
    int filling;    // a PUBLISH is arriving into the fill slot
    volatile uint32_t dropped;
} state;

// Copies a counted string into a terminated buffer of capacity bytes. lwIP
// and CYW43 take terminated strings, so a view holding a zero byte, or one
// that does not fit, is refused rather than silently shortened.
static int copy_text(char* into, size_t capacity, mm_pico_mqtt_text text) {
    if (text.size >= capacity) return 0;
    if (text.size != 0 && (text.data == NULL || memchr(text.data, 0, text.size) != NULL))
        return 0;
    if (text.size != 0) memcpy(into, text.data, text.size);
    into[text.size] = 0;
    return 1;
}

static int topic_text(char* into, mm_pico_mqtt_text topic) {
    return topic.size != 0 && copy_text(into, MM_PICO_MQTT_MAX_TOPIC + 1, topic);
}

static int from_error(err_t error) {
    switch (error) {
        case ERR_OK: return MM_PICO_MQTT_OK;
        case ERR_MEM: return MM_PICO_MQTT_BUSY;
        case ERR_CONN:
        case ERR_CLSD: return MM_PICO_MQTT_NOT_CONNECTED;
        case ERR_ISCONN:
        case ERR_ALREADY:
        case ERR_INPROGRESS: return MM_PICO_MQTT_BUSY;
        case ERR_TIMEOUT: return MM_PICO_MQTT_TIMEOUT;
        case ERR_ARG:
        case ERR_VAL: return MM_PICO_MQTT_BAD_ARGUMENT;
        case ERR_ABRT: return MM_PICO_MQTT_REFUSED;
        case ERR_RTE:
        case ERR_RST: return MM_PICO_MQTT_NETWORK_ERROR;
        default: return MM_PICO_MQTT_TRANSPORT_ERROR;
    }
}

static uint32_t remaining_ms(absolute_time_t deadline) {
    const int64_t left = absolute_time_diff_us(get_absolute_time(), deadline);
    if (left <= 0) return 0;
    return (uint32_t)((left + 999) / 1000);
}

// ---------------------------------------------------------------------------
// lwIP callbacks, run in the async context with lwIP's lock held.

static void connection_cb(mqtt_client_t* client, void* arg, mqtt_connection_status_t status) {
    (void)client;
    (void)arg;
    // mqtt_disconnect reports reason 0, which is also MQTT_CONNECT_ACCEPTED:
    // acceptance is real only while a connect waits for it.
    if (status == MQTT_CONNECT_ACCEPTED && state.connecting) {
        state.connected = 1;
    } else {
        state.connected = 0;
    }
    if (state.connecting) {
        state.connect_status = (int)status;
        state.connecting = 0;
    }
}

static void dns_cb(const char* name, const ip_addr_t* address, void* arg) {
    (void)name;
    if ((uint32_t)(uintptr_t)arg != state.dns_generation) return;
    if (address != NULL) {
        state.broker_address = *address;
        state.dns_found = 1;
    }
    state.dns_done = 1;
}

static void request_cb(void* arg, err_t error) {
    if ((uint32_t)(uintptr_t)arg != state.request_generation) return;
    state.request_error = error;
    state.request_done = 1;
}

static void publish_cb(void* arg, err_t error) {
    (void)arg;
    (void)error;
}

static void incoming_publish_cb(void* arg, const char* topic, u32_t total) {
    (void)arg;
    (void)total;
    state.filling = 0;
    const size_t size = strlen(topic);
    if (size > MM_PICO_MQTT_MAX_TOPIC || state.count == MM_PICO_MQTT_QUEUE) {
        ++state.dropped;
        return;
    }
    mm_pico_mqtt_message* slot =
        &state.queue[(state.head + state.count) % MM_PICO_MQTT_QUEUE];
    memcpy(slot->topic, topic, size);
    slot->topic_size = size;
    slot->payload_size = 0;
    slot->truncated = 0;
    state.filling = 1;
}

static void incoming_data_cb(void* arg, const u8_t* data, u16_t size, u8_t flags) {
    (void)arg;
    if (state.filling) {
        mm_pico_mqtt_message* slot =
            &state.queue[(state.head + state.count) % MM_PICO_MQTT_QUEUE];
        size_t room = MM_PICO_MQTT_MAX_PAYLOAD - slot->payload_size;
        size_t take = size;
        if (take > room) {
            take = room;
            slot->truncated = 1;
        }
        if (take != 0) memcpy(slot->payload + slot->payload_size, data, take);
        slot->payload_size += take;
    }
    if (flags & MQTT_DATA_FLAG_LAST) {
        if (state.filling) ++state.count;
        state.filling = 0;
    }
}

// ---------------------------------------------------------------------------
// The ABI.

int mm_pico_mqtt_initialize(void) {
    if (state.initialized) return MM_PICO_MQTT_OK;
    if (cyw43_arch_init() != 0) return MM_PICO_MQTT_TRANSPORT_ERROR;
    cyw43_arch_enable_sta_mode();
    state.timeout_ms = 30000u;
    state.initialized = 1;
    return MM_PICO_MQTT_OK;
}

static void leave_network(void) {
    cyw43_arch_lwip_begin();
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    cyw43_arch_lwip_end();
    state.network[0] = 0;
}

static int join_network(const mm_pico_mqtt_options* options, absolute_time_t deadline) {
    char network[MM_PICO_MQTT_MAX_NETWORK + 1];
    char secret[MM_PICO_MQTT_MAX_SECRET + 1];
    if (!copy_text(network, sizeof network, options->network) ||
        !copy_text(secret, sizeof secret, options->network_secret))
        return MM_PICO_MQTT_BAD_ARGUMENT;

    cyw43_arch_lwip_begin();
    const int up = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) == CYW43_LINK_UP;
    cyw43_arch_lwip_end();
    // Already on the network asked for, or on one and asked for none.
    if (up && (options->network.size == 0 || strcmp(network, state.network) == 0))
        return MM_PICO_MQTT_OK;
    if (options->network.size == 0) return MM_PICO_MQTT_BAD_ARGUMENT;
    // On another network: leave it, so the join below is the one named.
    if (up) leave_network();
    const int open = options->network_secret.size == 0;
    const uint32_t ms = remaining_ms(deadline);
    if (ms == 0) return MM_PICO_MQTT_TIMEOUT;
    const int result = cyw43_arch_wifi_connect_timeout_ms(
        network, open ? NULL : secret,
        open ? CYW43_AUTH_OPEN : CYW43_AUTH_WPA2_AES_PSK, ms);
    if (result == 0) {
        memcpy(state.network, network, sizeof state.network);
        return MM_PICO_MQTT_OK;
    }
    return result == PICO_ERROR_TIMEOUT ? MM_PICO_MQTT_TIMEOUT : MM_PICO_MQTT_NETWORK_ERROR;
}

static int resolve_broker(mm_pico_mqtt_text broker, absolute_time_t deadline) {
    char host[MM_PICO_MQTT_MAX_BROKER + 1];
    if (broker.size == 0 || !copy_text(host, sizeof host, broker))
        return MM_PICO_MQTT_BAD_ARGUMENT;
    if (ipaddr_aton(host, &state.broker_address)) return MM_PICO_MQTT_OK;

    const uint32_t generation = state.dns_generation + 1u;
    state.dns_generation = generation;
    state.dns_done = 0;
    state.dns_found = 0;
    cyw43_arch_lwip_begin();
    const err_t error = dns_gethostbyname(host, &state.broker_address, dns_cb,
                                          (void*)(uintptr_t)generation);
    cyw43_arch_lwip_end();
    if (error == ERR_OK) return MM_PICO_MQTT_OK;
    if (error != ERR_INPROGRESS) return MM_PICO_MQTT_NETWORK_ERROR;
    while (!state.dns_done) {
        if (time_reached(deadline)) {
            state.dns_generation = generation + 1u;
            return MM_PICO_MQTT_TIMEOUT;
        }
        sleep_ms(1);
    }
    return state.dns_found ? MM_PICO_MQTT_OK : MM_PICO_MQTT_NETWORK_ERROR;
}

int mm_pico_mqtt_connect(const mm_pico_mqtt_options* options) {
    if (options == NULL) return MM_PICO_MQTT_BAD_ARGUMENT;
    if (!state.initialized) return MM_PICO_MQTT_NOT_INITIALIZED;
    if (state.connected || state.connecting) return MM_PICO_MQTT_BUSY;
    if (options->port == 0 || options->timeout_ms == 0 || options->will_qos > 2 ||
        options->will_payload_size > MM_PICO_MQTT_MAX_WILL_PAYLOAD ||
        (options->will_payload_size != 0 && options->will_payload == NULL))
        return MM_PICO_MQTT_BAD_ARGUMENT;
    // MQTT 3.1.1 allows no password without a user name.
    if (options->username.size == 0 && options->password.size != 0)
        return MM_PICO_MQTT_BAD_ARGUMENT;
    if (!copy_text(state.client_id, sizeof state.client_id, options->client_id) ||
        !copy_text(state.username, sizeof state.username, options->username) ||
        !copy_text(state.password, sizeof state.password, options->password))
        return MM_PICO_MQTT_BAD_ARGUMENT;
    const int will = options->will_topic.size != 0;
    if (will && !topic_text(state.will_topic, options->will_topic))
        return MM_PICO_MQTT_BAD_ARGUMENT;

    const absolute_time_t deadline = make_timeout_time_ms(options->timeout_ms);
    int result = join_network(options, deadline);
    if (result != MM_PICO_MQTT_OK) return result;
    result = resolve_broker(options->broker, deadline);
    if (result != MM_PICO_MQTT_OK) return result;

    memset(&state.info, 0, sizeof state.info);
    state.info.client_id = state.client_id;
    state.info.client_user = options->username.size != 0 ? state.username : NULL;
    state.info.client_pass = options->password.size != 0 ? state.password : NULL;
    state.info.keep_alive = options->keep_alive_s;
    if (will) {
        // A zero length makes lwIP measure the payload with strlen, so an
        // empty will carries a terminator to measure.
        if (options->will_payload_size != 0)
            memcpy(state.will_payload, options->will_payload, options->will_payload_size);
        state.will_payload[options->will_payload_size] = 0;
        state.info.will_topic = state.will_topic;
        state.info.will_msg = (const char*)state.will_payload;
        state.info.will_msg_len = (u8_t)options->will_payload_size;
        state.info.will_qos = options->will_qos;
        state.info.will_retain = options->will_retain ? 1 : 0;
    }

    state.connecting = 1;
    state.connect_status = MQTT_CONNECT_TIMEOUT;
    cyw43_arch_lwip_begin();
    if (state.client == NULL) state.client = mqtt_client_new();
    err_t error = ERR_MEM;
    if (state.client != NULL) {
        mqtt_set_inpub_callback(state.client, incoming_publish_cb, incoming_data_cb, NULL);
        error = mqtt_client_connect(state.client, &state.broker_address, options->port,
                                    connection_cb, NULL, &state.info);
    }
    cyw43_arch_lwip_end();
    if (error != ERR_OK) {
        state.connecting = 0;
        return state.client == NULL ? MM_PICO_MQTT_TRANSPORT_ERROR : from_error(error);
    }

    while (state.connecting) {
        if (time_reached(deadline)) {
            cyw43_arch_lwip_begin();
            state.connecting = 0;
            mqtt_disconnect(state.client);
            state.connected = 0;
            cyw43_arch_lwip_end();
            return MM_PICO_MQTT_TIMEOUT;
        }
        sleep_ms(1);
    }
    state.timeout_ms = options->timeout_ms;
    switch (state.connect_status) {
        case MQTT_CONNECT_ACCEPTED: return MM_PICO_MQTT_OK;
        case MQTT_CONNECT_REFUSED_PROTOCOL_VERSION:
        case MQTT_CONNECT_REFUSED_IDENTIFIER:
        case MQTT_CONNECT_REFUSED_SERVER:
        case MQTT_CONNECT_REFUSED_USERNAME_PASS:
        case MQTT_CONNECT_REFUSED_NOT_AUTHORIZED_: return MM_PICO_MQTT_REFUSED;
        case MQTT_CONNECT_TIMEOUT: return MM_PICO_MQTT_TIMEOUT;
        default: return MM_PICO_MQTT_NETWORK_ERROR;
    }
}

int mm_pico_mqtt_disconnect(void) {
    if (!state.initialized) return MM_PICO_MQTT_NOT_INITIALIZED;
    if (state.client == NULL) return MM_PICO_MQTT_OK;
    cyw43_arch_lwip_begin();
    mqtt_disconnect(state.client);
    state.connected = 0;
    cyw43_arch_lwip_end();
    return MM_PICO_MQTT_OK;
}

int mm_pico_mqtt_connected(int* value) {
    if (value == NULL) return MM_PICO_MQTT_BAD_ARGUMENT;
    *value = state.connected;
    return state.initialized ? MM_PICO_MQTT_OK : MM_PICO_MQTT_NOT_INITIALIZED;
}

int mm_pico_mqtt_publish(mm_pico_mqtt_text topic, const uint8_t* payload, size_t size,
                         uint8_t qos, uint8_t retain) {
    char name[MM_PICO_MQTT_MAX_TOPIC + 1];
    if (!topic_text(name, topic) || qos > 2 || size > MM_PICO_MQTT_MAX_PAYLOAD ||
        (size != 0 && payload == NULL))
        return MM_PICO_MQTT_BAD_ARGUMENT;
    if (!state.initialized) return MM_PICO_MQTT_NOT_INITIALIZED;
    if (!state.connected) return MM_PICO_MQTT_NOT_CONNECTED;
    cyw43_arch_lwip_begin();
    const err_t error = mqtt_publish(state.client, name, payload, (u16_t)size, qos,
                                     retain ? 1 : 0, publish_cb, NULL);
    cyw43_arch_lwip_end();
    return from_error(error);
}

int mm_pico_mqtt_subscribe(mm_pico_mqtt_text topic, uint8_t qos, int subscribe) {
    char name[MM_PICO_MQTT_MAX_TOPIC + 1];
    if (!topic_text(name, topic) || qos > 2) return MM_PICO_MQTT_BAD_ARGUMENT;
    if (!state.initialized) return MM_PICO_MQTT_NOT_INITIALIZED;
    if (!state.connected) return MM_PICO_MQTT_NOT_CONNECTED;

    const uint32_t generation = state.request_generation + 1u;
    state.request_generation = generation;
    state.request_done = 0;
    const absolute_time_t deadline = make_timeout_time_ms(state.timeout_ms);
    cyw43_arch_lwip_begin();
    const err_t error = mqtt_sub_unsub(state.client, name, qos, request_cb,
                                       (void*)(uintptr_t)generation, subscribe ? 1 : 0);
    cyw43_arch_lwip_end();
    if (error != ERR_OK) return from_error(error);
    // A closing connection clears lwIP's pending requests without calling
    // them back, so losing the connection also ends the wait.
    while (!state.request_done) {
        if (!state.connected) return MM_PICO_MQTT_NOT_CONNECTED;
        if (time_reached(deadline)) {
            state.request_generation = generation + 1u;
            return MM_PICO_MQTT_TIMEOUT;
        }
        sleep_ms(1);
    }
    return from_error((err_t)state.request_error);
}

int mm_pico_mqtt_receive(mm_pico_mqtt_message* message, int* received) {
    if (message == NULL || received == NULL) return MM_PICO_MQTT_BAD_ARGUMENT;
    *received = 0;
    if (!state.initialized) return MM_PICO_MQTT_NOT_INITIALIZED;
    cyw43_arch_lwip_begin();
    if (state.count != 0) {
        *message = state.queue[state.head];
        state.head = (state.head + 1u) % MM_PICO_MQTT_QUEUE;
        --state.count;
        *received = 1;
    }
    cyw43_arch_lwip_end();
    return MM_PICO_MQTT_OK;
}

uint32_t mm_pico_mqtt_dropped(void) { return state.dropped; }

int mm_pico_mqtt_network(mm_pico_mqtt_network_info* info) {
    if (info == NULL) return MM_PICO_MQTT_BAD_ARGUMENT;
    memset(info, 0, sizeof *info);
    if (!state.initialized) return MM_PICO_MQTT_NOT_INITIALIZED;
    const size_t name_size = strlen(state.network);
    memcpy(info->name, state.network, name_size);
    info->name_size = name_size;
    cyw43_arch_lwip_begin();
    const int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    if (link == CYW43_LINK_UP) {
        const ip4_addr_t* address = netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]);
        info->address[0] = ip4_addr1(address);
        info->address[1] = ip4_addr2(address);
        info->address[2] = ip4_addr3(address);
        info->address[3] = ip4_addr4(address);
        int32_t rssi = 0;
        if (cyw43_wifi_get_rssi(&cyw43_state, &rssi) == 0) {
            info->rssi_dbm = rssi;
            info->rssi_known = 1;
        }
    }
    cyw43_arch_lwip_end();
    switch (link) {
        case CYW43_LINK_JOIN: info->state = MM_PICO_MQTT_NETWORK_JOINING; break;
        case CYW43_LINK_NOIP: info->state = MM_PICO_MQTT_NETWORK_NO_ADDRESS; break;
        case CYW43_LINK_UP: info->state = MM_PICO_MQTT_NETWORK_UP; break;
        case CYW43_LINK_FAIL: info->state = MM_PICO_MQTT_NETWORK_FAILED; break;
        case CYW43_LINK_NONET: info->state = MM_PICO_MQTT_NETWORK_NOT_FOUND; break;
        case CYW43_LINK_BADAUTH: info->state = MM_PICO_MQTT_NETWORK_BAD_AUTH; break;
        default: info->state = MM_PICO_MQTT_NETWORK_DOWN; break;
    }
    return MM_PICO_MQTT_OK;
}

int mm_pico_mqtt_leave(void) {
    if (!state.initialized) return MM_PICO_MQTT_NOT_INITIALIZED;
    if (state.connecting) return MM_PICO_MQTT_BUSY;
    if (state.client != NULL) {
        cyw43_arch_lwip_begin();
        mqtt_disconnect(state.client);
        state.connected = 0;
        cyw43_arch_lwip_end();
    }
    leave_network();
    return MM_PICO_MQTT_OK;
}
