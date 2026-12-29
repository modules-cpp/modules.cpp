// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module mm.mqtt;

namespace mm::mqtt {

namespace {

Client unserved;
Client* current = &unserved;

}

void set_client(Client& client) { current = &client; }

Client& selected_client() { return *current; }

}
