// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <cstddef>
#include <string_view>

import mm.mcu;
import mm.mqtt;

int main() {
    auto& client = mm::mqtt::selected_client();
    if (client.initialize() != mm::mqtt::Status::Ok) return 1;
    mm::mqtt::Options options;
    options.network = "ssid";
    options.network_secret = "secret123";
    options.broker = "broker.local";
    options.client_id = "pico";
    options.will.topic = "/online";
    if (client.connect(options) != mm::mqtt::Status::Ok) return 2;
    if (client.subscribe("/led", mm::mqtt::Qos::AtLeastOnce) != mm::mqtt::Status::Ok) return 3;
    for (;;) {
        mm::mqtt::Message message;
        bool received = false;
        if (client.receive(message, received) != mm::mqtt::Status::Ok) return 4;
        if (received) (void)client.publish("/echo", message.text());
        (void)mm::mcu::delay_ms(10);
    }
}
