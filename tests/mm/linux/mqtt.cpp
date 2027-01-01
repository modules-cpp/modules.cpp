// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// platform.linux.mqtt over libmosquitto and OpenSSL. Argument checks, closed
// ports, and TLS / mutual-TLS handshakes and round trips need no external
// daemon. The plain-TCP broker case uses MM_TEST_MQTT_BROKER and
// MM_TEST_MQTT_PORT (localhost:1883 by default) and skips cleanly when none
// answers.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/asn1.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/tls1.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

import mm.mqtt;
import mm.test;
import platform.linux.mqtt;

namespace {

using mm::mqtt::Qos;
using mm::mqtt::Status;
using mm::test::expect;

mm::mqtt::Client& client() { return platform::linux::mqtt_testing::client(); }

std::span<const std::byte> bytes(std::string_view text) {
    return std::as_bytes(std::span<const char>{text.data(), text.size()});
}

std::string broker() {
    const char* name = std::getenv("MM_TEST_MQTT_BROKER");
    return name != nullptr && *name != '\0' ? name : "localhost";
}

unsigned int port() {
    const char* text = std::getenv("MM_TEST_MQTT_PORT");
    const unsigned long value = text != nullptr ? std::strtoul(text, nullptr, 10) : 0;
    return value >= 1 && value <= 65535 ? static_cast<unsigned int>(value) : 1883;
}

std::string root() { return "mm-test/" + std::to_string(::getpid()); }

struct Credential {
    EVP_PKEY* pkey = nullptr;
    X509* x509 = nullptr;
    std::string cert_pem;
    std::string key_pem;

    Credential() = default;
    Credential(const Credential&) = delete;
    Credential& operator=(const Credential&) = delete;
    ~Credential() {
        if (x509 != nullptr) X509_free(x509);
        if (pkey != nullptr) EVP_PKEY_free(pkey);
    }
};

std::string bio_string(BIO* bio) {
    char* data = nullptr;
    const long length = BIO_ctrl(bio, BIO_CTRL_INFO, 0, &data);
    if (length <= 0 || data == nullptr) return {};
    return {data, static_cast<std::size_t>(length)};
}

bool add_extension(X509* issuer, X509* subject, int nid, const char* value) {
    X509V3_CTX context{};
    X509V3_set_ctx_nodb(&context);
    X509V3_set_ctx(&context, issuer, subject, nullptr, nullptr, 0);
    X509_EXTENSION* ext = X509V3_EXT_conf_nid(nullptr, &context, nid, value);
    if (ext == nullptr) return false;
    const bool ok = X509_add_ext(subject, ext, -1) == 1;
    X509_EXTENSION_free(ext);
    return ok;
}

bool issue_certificate(Credential& out, const char* common_name, const Credential* issuer,
                       bool is_ca, const char* san) {
    ERR_clear_error();
    out.pkey = EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256");
    out.x509 = X509_new();
    if (out.pkey == nullptr || out.x509 == nullptr) return false;
    if (X509_set_version(out.x509, 2) != 1) return false;
    static long next_serial = 1;
    if (ASN1_INTEGER_set(X509_get_serialNumber(out.x509), next_serial++) != 1) return false;
    if (X509_gmtime_adj(X509_getm_notBefore(out.x509), -60) == nullptr ||
        X509_gmtime_adj(X509_getm_notAfter(out.x509), 3600) == nullptr)
        return false;
    if (X509_set_pubkey(out.x509, out.pkey) != 1) return false;

    X509_NAME* subject = X509_get_subject_name(out.x509);
    if (subject == nullptr ||
        X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC,
                                   reinterpret_cast<const unsigned char*>(common_name), -1, -1,
                                   0) != 1)
        return false;
    X509* issuer_cert = issuer != nullptr ? issuer->x509 : out.x509;
    EVP_PKEY* signing_key = issuer != nullptr ? issuer->pkey : out.pkey;
    if (X509_set_issuer_name(out.x509, X509_get_subject_name(issuer_cert)) != 1) return false;
    if (!add_extension(issuer_cert, out.x509, NID_basic_constraints,
                       is_ca ? "critical,CA:TRUE" : "critical,CA:FALSE"))
        return false;
    if (san != nullptr && !add_extension(issuer_cert, out.x509, NID_subject_alt_name, san))
        return false;
    if (X509_sign(out.x509, signing_key, EVP_sha256()) <= 0) return false;

    BIO* cert_bio = BIO_new(BIO_s_mem());
    BIO* key_bio = BIO_new(BIO_s_mem());
    const bool wrote = cert_bio != nullptr && key_bio != nullptr &&
                       PEM_write_bio_X509(cert_bio, out.x509) == 1 &&
                       PEM_write_bio_PrivateKey(key_bio, out.pkey, nullptr, nullptr, 0, nullptr,
                                                nullptr) == 1;
    if (wrote) {
        out.cert_pem = bio_string(cert_bio);
        out.key_pem = bio_string(key_bio);
    }
    if (cert_bio != nullptr) BIO_free(cert_bio);
    if (key_bio != nullptr) BIO_free(key_bio);
    ERR_clear_error();
    return wrote && !out.cert_pem.empty() && !out.key_pem.empty();
}

// A minimal loopback TLS MQTT 3.1.1 server: accepts one connection at a time,
// completes the TLS handshake, records SNI and whether the client presented a
// certificate, answers CONNECT/SUBSCRIBE/UNSUBSCRIBE/PINGREQ, and echoes every
// PUBLISH back to the connected client (acknowledging QoS 1 with PUBACK).
class LoopbackTlsBroker {
public:
    LoopbackTlsBroker(const Credential& ca, const Credential& server, bool require_client_cert,
                      long min_proto = TLS1_2_VERSION, long max_proto = TLS1_3_VERSION) {
        ctx_ = SSL_CTX_new(TLS_server_method());
        expect(ctx_ != nullptr, "server SSL_CTX created");
        if (ctx_ == nullptr) return;
        expect(SSL_CTX_ctrl(ctx_, SSL_CTRL_SET_MIN_PROTO_VERSION, min_proto, nullptr) == 1 &&
                   SSL_CTX_ctrl(ctx_, SSL_CTRL_SET_MAX_PROTO_VERSION, max_proto, nullptr) == 1,
               "server TLS version bounds installed");
        expect(SSL_CTX_use_certificate(ctx_, server.x509) == 1 &&
                   SSL_CTX_use_PrivateKey(ctx_, server.pkey) == 1,
               "server certificate and key installed");
        SSL_CTX_set_cert_cb(ctx_, &on_cert, this);
        if (require_client_cert) {
            X509_STORE* store = SSL_CTX_get_cert_store(ctx_);
            expect(store != nullptr && X509_STORE_add_cert(store, ca.x509) == 1,
                   "server CA store loaded");
            SSL_CTX_set_verify(ctx_, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
        }

        listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
        expect(listener_ >= 0, "loopback listener opens");
        int reuse = 1;
        (void)::setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        expect(::bind(listener_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0 &&
                   ::listen(listener_, 8) == 0,
               "loopback listener binds and listens");
        socklen_t len = sizeof addr;
        expect(::getsockname(listener_, reinterpret_cast<sockaddr*>(&addr), &len) == 0,
               "loopback listener port queried");
        port_ = ntohs(addr.sin_port);
        worker_ = std::thread{&LoopbackTlsBroker::serve, this};
    }

    LoopbackTlsBroker(const LoopbackTlsBroker&) = delete;
    LoopbackTlsBroker& operator=(const LoopbackTlsBroker&) = delete;

    ~LoopbackTlsBroker() {
        stop_.store(true);
        if (worker_.joinable()) worker_.join();
        if (listener_ >= 0) ::close(listener_);
        if (ctx_ != nullptr) SSL_CTX_free(ctx_);
        ERR_clear_error();
    }

    [[nodiscard]] unsigned int port() const { return port_; }

    [[nodiscard]] std::string last_sni() const {
        const std::lock_guard<std::mutex> lock{mutex_};
        return last_sni_;
    }

    [[nodiscard]] bool last_had_peer_cert() const {
        const std::lock_guard<std::mutex> lock{mutex_};
        return last_had_peer_cert_;
    }

    [[nodiscard]] std::string last_protocol() const {
        const std::lock_guard<std::mutex> lock{mutex_};
        return last_protocol_;
    }

private:
    static int on_cert(SSL* ssl, void* arg) {
        auto& self = *static_cast<LoopbackTlsBroker*>(arg);
        const char* sni = SSL_get_servername(ssl, TLSEXT_NAMETYPE_host_name);
        const std::lock_guard<std::mutex> lock{self.mutex_};
        self.last_sni_ = sni != nullptr ? sni : "";
        return 1;
    }

    static bool ssl_read_exact(SSL* ssl, std::uint8_t* dst, std::size_t count) {
        std::size_t done = 0;
        while (done < count) {
            const int got = SSL_read(ssl, dst + done, static_cast<int>(count - done));
            if (got <= 0) return false;
            done += static_cast<std::size_t>(got);
        }
        return true;
    }

    static bool ssl_write_all(SSL* ssl, const std::uint8_t* src, std::size_t count) {
        std::size_t done = 0;
        while (done < count) {
            const int sent = SSL_write(ssl, src + done, static_cast<int>(count - done));
            if (sent <= 0) return false;
            done += static_cast<std::size_t>(sent);
        }
        return true;
    }

    static bool read_packet(SSL* ssl, std::uint8_t& header, std::vector<std::uint8_t>& body) {
        if (!ssl_read_exact(ssl, &header, 1)) return false;
        std::size_t length = 0;
        std::size_t shift = 0;
        for (int i = 0; i < 4; ++i) {
            std::uint8_t encoded = 0;
            if (!ssl_read_exact(ssl, &encoded, 1)) return false;
            length |= static_cast<std::size_t>(encoded & 0x7fu) << shift;
            if ((encoded & 0x80u) == 0) {
                body.resize(length);
                return length == 0 || ssl_read_exact(ssl, body.data(), length);
            }
            shift += 7;
        }
        return false;
    }

    static void append_remaining_length(std::vector<std::uint8_t>& packet, std::size_t length) {
        do {
            std::uint8_t byte = static_cast<std::uint8_t>(length & 0x7fu);
            length >>= 7;
            if (length != 0) byte |= 0x80u;
            packet.push_back(byte);
        } while (length != 0);
    }

    void handle_session(SSL* ssl) {
        bool subscribed = false;
        std::uint8_t header = 0;
        std::vector<std::uint8_t> body;
        while (!stop_.load() && read_packet(ssl, header, body)) {
            const std::uint8_t type = header >> 4;
            if (type == 1) {  // CONNECT -> CONNACK
                const std::array<std::uint8_t, 4> connack{0x20, 0x02, 0x00, 0x00};
                if (!ssl_write_all(ssl, connack.data(), connack.size())) break;
            } else if (type == 8 && body.size() >= 2) {  // SUBSCRIBE -> SUBACK
                subscribed = true;
                const std::uint8_t granted =
                    static_cast<std::uint8_t>(body.back() <= 2 ? body.back() : 0);
                const std::array<std::uint8_t, 5> suback{0x90, 0x03, body[0], body[1], granted};
                if (!ssl_write_all(ssl, suback.data(), suback.size())) break;
            } else if (type == 10 && body.size() >= 2) {  // UNSUBSCRIBE -> UNSUBACK
                subscribed = false;
                const std::array<std::uint8_t, 4> unsuback{0xb0, 0x02, body[0], body[1]};
                if (!ssl_write_all(ssl, unsuback.data(), unsuback.size())) break;
            } else if (type == 3 && body.size() >= 2) {  // PUBLISH
                const std::uint8_t qos = static_cast<std::uint8_t>((header >> 1) & 0x03u);
                const std::size_t topic_len =
                    (static_cast<std::size_t>(body[0]) << 8) | body[1];
                std::size_t offset = 2 + topic_len;
                if (offset > body.size()) break;
                if (qos == 1) {
                    if (offset + 2 > body.size()) break;
                    const std::array<std::uint8_t, 4> puback{0x40, 0x02, body[offset],
                                                             body[offset + 1]};
                    offset += 2;
                    if (!ssl_write_all(ssl, puback.data(), puback.size())) break;
                }
                if (subscribed) {
                    std::vector<std::uint8_t> echo;
                    echo.push_back(0x30);  // QoS 0 delivery to subscriber
                    const std::size_t payload_len = body.size() - offset;
                    append_remaining_length(echo, 2 + topic_len + payload_len);
                    echo.insert(echo.end(), body.begin(),
                                body.begin() + static_cast<std::ptrdiff_t>(2 + topic_len));
                    echo.insert(echo.end(), body.begin() + static_cast<std::ptrdiff_t>(offset),
                                body.end());
                    if (!ssl_write_all(ssl, echo.data(), echo.size())) break;
                }
            } else if (type == 12) {  // PINGREQ -> PINGRESP
                const std::array<std::uint8_t, 2> pingresp{0xd0, 0x00};
                if (!ssl_write_all(ssl, pingresp.data(), pingresp.size())) break;
            } else if (type == 14) {  // DISCONNECT
                break;
            }
        }
    }

    void serve() {
        while (!stop_.load()) {
            pollfd pfd{listener_, POLLIN, 0};
            if (::poll(&pfd, 1, 20) <= 0 || (pfd.revents & POLLIN) == 0) continue;
            const int accepted = ::accept(listener_, nullptr, nullptr);
            if (accepted < 0) continue;
            timeval tv{2, 0};
            (void)::setsockopt(accepted, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            (void)::setsockopt(accepted, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

            SSL* ssl = SSL_new(ctx_);
            if (ssl != nullptr) {
                (void)SSL_set_fd(ssl, accepted);
                const int accepted_tls = SSL_accept(ssl);
                X509* peer = SSL_get1_peer_certificate(ssl);
                const char* protocol = accepted_tls == 1 ? SSL_get_version(ssl) : nullptr;
                {
                    const std::lock_guard<std::mutex> lock{mutex_};
                    last_had_peer_cert_ = peer != nullptr;
                    last_protocol_ = protocol != nullptr ? protocol : "";
                }
                if (peer != nullptr) X509_free(peer);
                if (accepted_tls == 1) {
                    handle_session(ssl);
                    (void)SSL_shutdown(ssl);
                }
                SSL_free(ssl);
                ERR_clear_error();
            }
            ::close(accepted);
        }
    }

    SSL_CTX* ctx_ = nullptr;
    int listener_ = -1;
    unsigned int port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread worker_;
    mutable std::mutex mutex_;
    std::string last_sni_;
    std::string last_protocol_;
    bool last_had_peer_cert_ = false;
};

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

    options.broker = "127.0.0.1";
    options.tls.enabled = true;
    options.tls.client_cert_pem = bytes("cert-only");
    expect(client().connect(options) == Status::BadArgument,
           "a client certificate without a private key is refused");
    options.tls.client_cert_pem = {};
    options.tls.client_key_pem = bytes("key-only");
    expect(client().connect(options) == Status::BadArgument,
           "a client private key without a certificate is refused");
    options.tls.client_key_pem = {};
    constexpr char embedded_nul[] = {'b', 'a', '\0', 'd'};
    options.tls.server_name = {embedded_nul, sizeof embedded_nul};
    expect(client().connect(options) == Status::BadArgument,
           "a server_name containing a zero byte is refused");
    options.tls.server_name = {};
    options.tls.version = static_cast<mm::mqtt::TlsVersion>(99);
    expect(client().connect(options) == Status::BadArgument,
           "an unknown TLS version enumerator is refused");
    options.tls.version = mm::mqtt::TlsVersion::Any;
    options.tls.ca_pem = bytes("not-a-valid-pem");
    expect(client().connect(options) == Status::TlsError,
           "a malformed CA PEM reports Status::TlsError");
    options.tls.ca_pem = {};
    options.tls.verify = false;
    options.tls.client_cert_pem = bytes("not-a-cert");
    options.tls.client_key_pem = bytes("not-a-key");
    expect(client().connect(options) == Status::TlsError,
           "malformed client credentials report Status::TlsError");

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
    options.port = 1;  // nothing listens on tcpmux
    options.client_id = "mm-test-closed";
    options.timeout_ms = 3000;
    const auto started = std::chrono::steady_clock::now();
    expect(client().connect(options) == Status::NetworkError,
           "a refused TCP connection is a network error");
    expect(std::chrono::steady_clock::now() - started < std::chrono::seconds{3},
           "and is reported without waiting for the timeout");

    options.tls.enabled = true;
    options.tls.verify = false;
    expect(client().connect(options) == Status::NetworkError,
           "a refused TCP port remains NetworkError even when TLS is enabled");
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

void tls_verification_sni_and_round_trip() {
    Credential ca;
    Credential other_ca;
    Credential server;
    expect(issue_certificate(ca, "Test Root CA", nullptr, true, nullptr) &&
               issue_certificate(other_ca, "Other Root CA", nullptr, true, nullptr) &&
               issue_certificate(server, "broker.example", &ca, false, "DNS:broker.example"),
           "in-memory CA and server certificates issue");

    LoopbackTlsBroker tls_broker{ca, server, false};

    // 1. Verified TLS connection to 127.0.0.1 with server_name = broker.example.
    mm::mqtt::Options options;
    options.broker = "127.0.0.1";
    options.port = tls_broker.port();
    options.client_id = "mm-tls-verified";
    options.timeout_ms = 3000;
    options.tls = {
        .enabled = true,
        .ca_pem = bytes(ca.cert_pem),
        .server_name = "broker.example",
        .verify = true,
    };
    expect(client().connect(options) == Status::Ok,
           "verified TLS connects when CA and server_name match");
    expect(tls_broker.last_sni() == "broker.example",
           "server_name is sent as TLS SNI");
    expect(tls_broker.last_protocol() == "TLSv1.3",
           "TlsVersion::Any negotiates TLS 1.3 when both peers support it");
    expect(client().subscribe("tls/#", Qos::AtLeastOnce) == Status::Ok,
           "subscribes over TLS");
    expect(client().publish("tls/a", "encrypted-0", Qos::AtMostOnce, false) == Status::Ok,
           "publishes QoS 0 over TLS");
    mm::mqtt::Message message;
    expect(receive_within(message, std::chrono::seconds{2}) && message.topic() == "tls/a" &&
               message.text() == "encrypted-0",
           "receives QoS 0 message over TLS");
    expect(client().publish("tls/b", "encrypted-1", Qos::AtLeastOnce, false) == Status::Ok,
           "publishes QoS 1 over TLS");
    expect(receive_within(message, std::chrono::seconds{2}) && message.topic() == "tls/b" &&
               message.text() == "encrypted-1",
           "receives QoS 1 message over TLS");
    expect(client().unsubscribe("tls/#") == Status::Ok && client().disconnect() == Status::Ok,
           "unsubscribes and disconnects cleanly over TLS");

    // 1b. Explicit TLS version pinning (Tls1_2 vs Tls1_3) and version mismatch failure.
    options.tls.version = mm::mqtt::TlsVersion::Tls1_2;
    expect(client().connect(options) == Status::Ok && tls_broker.last_protocol() == "TLSv1.2",
           "TlsVersion::Tls1_2 pins the session to TLS 1.2 against a 1.2/1.3 broker");
    expect(client().disconnect() == Status::Ok, "disconnects after TLS 1.2 session");

    options.tls.version = mm::mqtt::TlsVersion::Tls1_3;
    expect(client().connect(options) == Status::Ok && tls_broker.last_protocol() == "TLSv1.3",
           "TlsVersion::Tls1_3 pins the session to TLS 1.3");
    expect(client().disconnect() == Status::Ok, "disconnects after TLS 1.3 session");

    {
        LoopbackTlsBroker tls12_only_broker{ca, server, false, TLS1_2_VERSION, TLS1_2_VERSION};
        mm::mqtt::Options v_opts = options;
        v_opts.port = tls12_only_broker.port();
        v_opts.tls.version = mm::mqtt::TlsVersion::Tls1_3;
        expect(client().connect(v_opts) == Status::TlsError,
               "TlsVersion::Tls1_3 refuses to downgrade to a TLS-1.2-only broker");
        v_opts.tls.version = mm::mqtt::TlsVersion::Any;
        expect(client().connect(v_opts) == Status::Ok &&
                   tls12_only_broker.last_protocol() == "TLSv1.2",
               "TlsVersion::Any negotiates TLS 1.2 with a TLS-1.2-only broker");
        expect(client().disconnect() == Status::Ok, "disconnects from TLS-1.2-only broker");
    }
    options.tls.version = mm::mqtt::TlsVersion::Any;

    // 2. Empty server_name defaults to broker ("127.0.0.1"): omits SNI and fails SAN check.
    options.tls.server_name = {};
    expect(client().connect(options) == Status::TlsError,
           "defaulting peer verification to 127.0.0.1 rejects a DNS-only certificate");
    expect(tls_broker.last_sni().empty(),
           "an IPv4 broker literal is not sent in the TLS SNI extension");

    // 3. Wrong server_name fails peer hostname check.
    options.tls.server_name = "wrong.example";
    expect(client().connect(options) == Status::TlsError,
           "mismatched server_name reports Status::TlsError");
    expect(tls_broker.last_sni() == "wrong.example", "the requested SNI was sent");

    // 4. Untrusted CA fails chain verification.
    options.tls.server_name = "broker.example";
    options.tls.ca_pem = bytes(other_ca.cert_pem);
    expect(client().connect(options) == Status::TlsError,
           "untrusted CA reports Status::TlsError");

    // 5. Empty ca_pem uses the OS trust store, which rejects the private CA.
    options.tls.ca_pem = {};
    expect(client().connect(options) == Status::TlsError,
           "OS trust store rejects a private test CA with Status::TlsError");

    // 6. verify = false permits an untrusted certificate without a CA PEM.
    options.tls.verify = false;
    options.tls.server_name = {};
    expect(client().connect(options) == Status::Ok,
           "verify = false connects without CA or hostname match");
    expect(client().disconnect() == Status::Ok, "disconnects after insecure TLS session");

    // 7. TLS client hitting a plain-TCP non-TLS port reports TlsError without SIGPIPE.
    const int plain_listener = ::socket(AF_INET, SOCK_STREAM, 0);
    expect(plain_listener >= 0, "plain listener opens");
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    expect(::bind(plain_listener, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0 &&
               ::listen(plain_listener, 2) == 0,
           "plain listener binds");
    socklen_t len = sizeof addr;
    expect(::getsockname(plain_listener, reinterpret_cast<sockaddr*>(&addr), &len) == 0,
           "plain listener port queried");
    std::thread plain_peer{[plain_listener] {
        const int fd = ::accept(plain_listener, nullptr, nullptr);
        if (fd >= 0) {
            constexpr char banner[] = "HTTP/1.1 400 Bad Request\r\n\r\n";
            (void)::send(fd, banner, sizeof banner - 1, MSG_NOSIGNAL);
            ::close(fd);
        }
    }};
    options.port = ntohs(addr.sin_port);
    expect(client().connect(options) == Status::TlsError,
           "non-TLS bytes on a TLS connection report Status::TlsError");
    plain_peer.join();
    ::close(plain_listener);
}

void mutual_tls_authentication() {
    Credential ca;
    Credential other_ca;
    Credential server;
    Credential valid_client;
    Credential untrusted_client;
    expect(issue_certificate(ca, "mTLS Root CA", nullptr, true, nullptr) &&
               issue_certificate(other_ca, "Foreign CA", nullptr, true, nullptr) &&
               issue_certificate(server, "broker.example", &ca, false, "DNS:broker.example") &&
               issue_certificate(valid_client, "device-01", &ca, false, nullptr) &&
               issue_certificate(untrusted_client, "intruder", &other_ca, false, nullptr),
           "mTLS certificates issue");

    LoopbackTlsBroker mtls_broker{ca, server, true};

    mm::mqtt::Options options;
    options.broker = "127.0.0.1";
    options.port = mtls_broker.port();
    options.client_id = "mm-mtls";
    options.timeout_ms = 3000;
    options.tls = {
        .enabled = true,
        .ca_pem = bytes(ca.cert_pem),
        .server_name = "broker.example",
        .verify = true,
    };

    // 1. Mismatched client cert and private key is caught locally as TlsError.
    options.tls.client_cert_pem = bytes(valid_client.cert_pem);
    options.tls.client_key_pem = bytes(untrusted_client.key_pem);
    expect(client().connect(options) == Status::TlsError,
           "mismatched client certificate and private key reports Status::TlsError");

    // 2. Omitting client credentials when the broker requires them reports TlsError.
    options.tls.client_cert_pem = {};
    options.tls.client_key_pem = {};
    expect(client().connect(options) == Status::TlsError,
           "missing client certificate reports Status::TlsError without SIGPIPE");

    // 3. Presenting a client certificate from an untrusted CA reports TlsError.
    options.tls.client_cert_pem = bytes(untrusted_client.cert_pem);
    options.tls.client_key_pem = bytes(untrusted_client.key_pem);
    expect(client().connect(options) == Status::TlsError,
           "untrusted client certificate reports Status::TlsError without SIGPIPE");

    // 4. Valid client certificate + key authenticates and exchanges messages.
    options.tls.client_cert_pem = bytes(valid_client.cert_pem);
    options.tls.client_key_pem = bytes(valid_client.key_pem);
    expect(client().connect(options) == Status::Ok && mtls_broker.last_had_peer_cert(),
           "mutual TLS connects and presents the client certificate");
    expect(client().subscribe("mtls/echo", Qos::AtLeastOnce) == Status::Ok &&
               client().publish("mtls/echo", "mutual-ok", Qos::AtLeastOnce, false) == Status::Ok,
           "subscribes and publishes over mutual TLS");
    mm::mqtt::Message message;
    expect(receive_within(message, std::chrono::seconds{2}) && message.topic() == "mtls/echo" &&
               message.text() == "mutual-ok",
           "receives echoed message over mutual TLS");
    expect(client().disconnect() == Status::Ok, "disconnects cleanly after mutual TLS");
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
                    .payload = bytes(offline),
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
    {"platform.linux.mqtt TLS and SNI", tls_verification_sni_and_round_trip},
    {"platform.linux.mqtt mutual TLS", mutual_tls_authentication},
    {"platform.linux.mqtt round trip", a_round_trip_through_the_broker},
};
const mm::test::registrar registrar{"platform.linux.mqtt", cases};

}  // namespace
