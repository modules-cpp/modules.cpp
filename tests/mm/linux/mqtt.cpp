// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// platform.linux.mqtt over libmosquitto. The first cases need no broker. The
// round trip needs one: MM_TEST_MQTT_BROKER and MM_TEST_MQTT_PORT name it
// (localhost:1883 by default),
// and when none answers that case says so and passes, so the suite runs on a
// machine without a broker.
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unistd.h>

import mm.mqtt;
import mm.test;
import platform.linux.mqtt;

namespace {

using mm::mqtt::Qos;
using mm::mqtt::Status;
using mm::test::expect;

mm::mqtt::Client& client() { return platform::linux::mqtt_testing::client(); }

std::string broker() {
    const char* name = std::getenv("MM_TEST_MQTT_BROKER");
    return name != nullptr && *name != '\0' ? name : "localhost";
}

unsigned int port() {
    const char* text = std::getenv("MM_TEST_MQTT_PORT");
    const unsigned long value = text != nullptr ? std::strtoul(text, nullptr, 10) : 0;
    return value >= 1 && value <= 65535 ? static_cast<unsigned int>(value) : 1883;
}

// A topic root no other run shares.
std::string root() { return "mm-test/" + std::to_string(::getpid()); }

void arguments_are_checked_without_a_broker() {
    expect(client().initialize() == Status::Ok, "the library initializes");
    expect(client().initialize() == Status::Ok, "and again, harmlessly");

    mm::mqtt::Options options;
    options.broker = "localhost";
    options.port = 0;
    expect(client().connect(options) == Status::BadArgument, "port zero is refused");
    options.port = 1883;
    options.password = "secret";
    expect(client().connect(options) == Status::BadArgument,
           "a password without a user name is refused");
    options.password = {};
    options.broker = {};
    expect(client().connect(options) == Status::BadArgument, "an empty broker is refused");
    options.broker = "localhost";
    options.tls.enabled = true;
    expect(client().connect(options) == Status::Unsupported,
           "TLS is refused rather than downgraded to plain TCP");

    bool connected = true;
    expect(client().connected(connected) == Status::Ok && !connected, "not connected");
    expect(client().publish("/t", "x") == Status::NotConnected, "publish needs a connection");
    expect(client().subscribe("/t", Qos::AtMostOnce) == Status::NotConnected,
           "subscribe needs a connection");
    expect(client().publish("", "x") == Status::BadArgument, "an empty topic is refused");
    const std::string long_topic(mm::mqtt::max_topic_length + 1, 'a');
    expect(client().publish(long_topic, "x") == Status::BadArgument,
           "a topic over the limit is refused");

    mm::mqtt::Message message;
    bool received = true;
    expect(client().receive(message, received) == Status::Ok && !received,
           "nothing is received");
    mm::mqtt::NetworkInfo network;
    expect(client().network(network) == Status::Ok &&
               network.state == mm::mqtt::NetworkState::Up && network.name().empty(),
           "the host's network is up and has no name");
    expect(client().leave_network() == Status::Unsupported,
           "leaving the host's network is unsupported");
    expect(client().disconnect() == Status::Ok, "disconnecting while disconnected is Ok");
}

void a_closed_port_is_a_network_error() {
    mm::mqtt::Options options;
    options.broker = "127.0.0.1";
    options.port = 1;   // nothing listens on tcpmux
    options.client_id = "mm-test-closed";
    options.timeout_ms = 3000;
    const auto started = std::chrono::steady_clock::now();
    const auto status = client().connect(options);
    expect(status == Status::NetworkError, "a refused TCP connection is a network error");
    expect(std::chrono::steady_clock::now() - started < std::chrono::seconds{3},
           "and is reported without waiting for the timeout");
}

bool receive_within(mm::mqtt::Message& message, std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < deadline) {
        bool received = false;
        if (client().receive(message, received) != Status::Ok) return false;
        if (received) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return false;
}

void a_round_trip_through_the_broker() {
    const auto host = broker();
    const auto topics = root();
    const auto will = topics + "/online";
    const auto id = "mm-test-" + std::to_string(::getpid());
    constexpr std::string_view offline = "0";
    mm::mqtt::Options options;
    options.broker = host;
    options.port = port();
    options.client_id = id;
    options.timeout_ms = 5000;
    options.will = {.topic = will,
                    .payload = std::as_bytes(std::span<const char>{offline.data(), offline.size()}),
                    .qos = Qos::AtLeastOnce,
                    .retain = false};
    const auto connected = client().connect(options);
    if (connected == Status::NetworkError || connected == Status::Timeout) {
        std::cout << "  (no MQTT broker at " << host << ":" << port()
                  << "; the round trip is skipped -- set MM_TEST_MQTT_BROKER and "
                     "MM_TEST_MQTT_PORT)\n";
        return;
    }
    expect(connected == Status::Ok, "connects to the broker");
    if (connected != Status::Ok) return;
    expect(client().connect(options) == Status::Busy, "connecting while connected is Busy");
    bool is_connected = false;
    expect(client().connected(is_connected) == Status::Ok && is_connected, "is connected");

    mm::mqtt::NetworkInfo network;
    expect(client().network(network) == Status::Ok &&
               (network.address[0] != 0 || network.address[3] != 0),
           "the connection's local address is reported");

    const auto filter = topics + "/#";
    expect(client().subscribe(filter, Qos::AtLeastOnce) == Status::Ok,
           "subscribes, waiting for SUBACK");

    const auto first = topics + "/a";
    expect(client().publish(first, "hello", Qos::AtMostOnce, false) == Status::Ok,
           "publishes at QoS 0");
    mm::mqtt::Message message;
    expect(receive_within(message, std::chrono::seconds{3}) && message.topic() == first &&
               message.text() == "hello" && !message.truncated,
           "its own QoS 0 message comes back");

    const auto second = topics + "/b";
    const std::string payload(mm::mqtt::max_payload_length, 'z');
    expect(client().publish(second, payload, Qos::AtLeastOnce, false) == Status::Ok,
           "publishes the largest payload at QoS 1");
    expect(receive_within(message, std::chrono::seconds{3}) && message.topic() == second &&
               message.text() == payload,
           "and it comes back whole");
    const std::string too_large(mm::mqtt::max_payload_length + 1, 'z');
    expect(client().publish(second, too_large) == Status::BadArgument,
           "a payload over the limit is refused");

    expect(client().unsubscribe(filter) == Status::Ok, "unsubscribes, waiting for UNSUBACK");
    expect(client().publish(first, "after", Qos::AtLeastOnce, false) == Status::Ok,
           "publishes after unsubscribing");
    expect(!receive_within(message, std::chrono::milliseconds{300}),
           "and nothing comes back");

    expect(client().disconnect() == Status::Ok, "disconnects");
    expect(client().connected(is_connected) == Status::Ok && !is_connected,
           "and is disconnected");
    expect(client().dropped() == 0, "nothing was dropped");
}

const mm::test::case_ cases[]{
    {"platform.linux.mqtt arguments", arguments_are_checked_without_a_broker},
    {"platform.linux.mqtt closed port", a_closed_port_is_a_network_error},
    {"platform.linux.mqtt round trip", a_round_trip_through_the_broker},
};
const mm::test::registrar registrar{"platform.linux.mqtt", cases};

}  // namespace
