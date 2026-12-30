// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

import mm.mqtt;
import mm.test;

namespace {

using mm::mqtt::Qos;
using mm::mqtt::Status;
using mm::test::expect;

class RecordingClient : public mm::mqtt::Client {
public:
    using mm::mqtt::Client::publish;

    [[nodiscard]] Status initialize() override {
        ++initialized;
        return Status::Ok;
    }
    [[nodiscard]] Status connect(const mm::mqtt::Options& options) override {
        broker = std::string{options.broker};
        port = options.port;
        is_connected = true;
        return Status::Ok;
    }
    [[nodiscard]] Status disconnect() override {
        is_connected = false;
        return Status::Ok;
    }
    [[nodiscard]] Status connected(bool& value) override {
        value = is_connected;
        return Status::Ok;
    }
    [[nodiscard]] Status publish(std::string_view topic, std::span<const std::byte> payload,
                                 Qos qos, bool retain) override {
        if (!is_connected) return Status::NotConnected;
        last_topic = std::string{topic};
        last_payload.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        last_qos = qos;
        last_retain = retain;
        return Status::Ok;
    }
    [[nodiscard]] Status subscribe(std::string_view topic, Qos) override {
        subscribed = std::string{topic};
        return Status::Ok;
    }
    [[nodiscard]] Status receive(mm::mqtt::Message& message, bool& received) override {
        received = pending;
        if (!pending) return Status::Ok;
        constexpr std::string_view topic = "/led";
        constexpr std::string_view text = "on";
        std::copy(topic.begin(), topic.end(), message.topic_buffer.begin());
        message.topic_length = topic.size();
        std::transform(text.begin(), text.end(), message.payload_buffer.begin(),
                       [](char ch) { return static_cast<std::byte>(ch); });
        message.payload_length = text.size();
        pending = false;
        return Status::Ok;
    }

    int initialized = 0;
    bool is_connected = false;
    bool pending = true;
    std::string broker;
    unsigned int port = 0;
    std::string last_topic;
    std::string last_payload;
    Qos last_qos = Qos::AtMostOnce;
    bool last_retain = false;
    std::string subscribed;
};

void an_unserved_client_answers_unsupported() {
    mm::mqtt::Client bare;
    mm::mqtt::Message message;
    bool flag = true;
    expect(bare.initialize() == Status::Unsupported,
           "an unserved client answers rather than failing to link");
    expect(bare.connect({}) == Status::Unsupported, "so does connect");
    expect(bare.disconnect() == Status::Unsupported, "so does disconnect");
    expect(bare.connected(flag) == Status::Unsupported && !flag,
           "connected answers Unsupported and false");
    expect(bare.publish("/t", "x") == Status::Unsupported, "so does publish");
    expect(bare.subscribe("/t", Qos::AtLeastOnce) == Status::Unsupported, "so does subscribe");
    expect(bare.unsubscribe("/t") == Status::Unsupported, "so does unsubscribe");
    flag = true;
    expect(bare.receive(message, flag) == Status::Unsupported && !flag,
           "receive answers Unsupported and nothing received");
    expect(bare.dropped() == 0, "an unserved client drops nothing");
    mm::mqtt::NetworkInfo info;
    info.name_length = 3;
    expect(bare.network(info) == Status::Unsupported &&
               info.state == mm::mqtt::NetworkState::Down && info.name().empty(),
           "network answers Unsupported and an empty, down network");
    expect(bare.leave_network() == Status::Unsupported, "so does leave_network");
}

void a_registered_client_is_selected() {
    RecordingClient recording;
    mm::mqtt::set_client(recording);
    auto& client = mm::mqtt::selected_client();
    expect(client.initialize() == Status::Ok && recording.initialized == 1,
           "the selected client is the registered one");
    mm::mqtt::Options options;
    options.broker = "broker.local";
    expect(options.port == 1883, "the default port is MQTT's plain port");
    expect(client.connect(options) == Status::Ok && recording.broker == "broker.local",
           "connect reaches the client with its options");
    bool connected = false;
    expect(client.connected(connected) == Status::Ok && connected, "connected is reported");
}

void text_publishes_as_bytes() {
    RecordingClient recording;
    mm::mqtt::set_client(recording);
    auto& client = mm::mqtt::selected_client();
    expect(client.publish("/t", "x") == Status::NotConnected,
           "the client's own status comes back through the text spelling");
    expect(client.connect({}) == Status::Ok, "connects");
    expect(client.publish("/temperature", "21.50", Qos::AtLeastOnce, true) == Status::Ok,
           "text publishes");
    expect(recording.last_topic == "/temperature" && recording.last_payload == "21.50" &&
               recording.last_qos == Qos::AtLeastOnce && recording.last_retain,
           "the text arrives as its bytes with QoS and retain intact");
}

void a_message_views_its_own_buffers() {
    RecordingClient recording;
    mm::mqtt::set_client(recording);
    mm::mqtt::Message message;
    bool received = false;
    expect(mm::mqtt::selected_client().receive(message, received) == Status::Ok && received,
           "a queued message is received");
    expect(message.topic() == "/led" && message.text() == "on" &&
               message.payload().size() == 2 && !message.truncated,
           "topic, text, and payload view the received bytes");
    expect(mm::mqtt::selected_client().receive(message, received) == Status::Ok && !received,
           "an empty queue receives nothing");
    expect(message.topic_buffer.size() == mm::mqtt::max_topic_length &&
               message.payload_buffer.size() == mm::mqtt::max_payload_length,
           "a Message holds the interface's limits");
}

const mm::test::case_ cases[] = {
    {"unserved answers Unsupported", &an_unserved_client_answers_unsupported},
    {"a registered client is selected", &a_registered_client_is_selected},
    {"text publishes as bytes", &text_publishes_as_bytes},
    {"a message views its own buffers", &a_message_views_its_own_buffers},
};

const mm::test::registrar reg{"mm.mqtt", cases};

}  // namespace
