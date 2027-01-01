// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
//
// lwIP's configuration for a program that links platform.pico.mqtt. The Pico
// SDK compiles lwIP into the image and lwIP reads this header by name, so the
// bridge puts this directory on the include path only for such a program.
// It follows the Pico SDK examples' common settings: NO_SYS with the
// thread-safe background architecture, DHCP, DNS, and TCP.

#ifndef MM_PICO_MQTT_LWIPOPTS_H
#define MM_PICO_MQTT_LWIPOPTS_H

#ifndef MM_PICO_MQTT_TLS_LEVEL
#define MM_PICO_MQTT_TLS_LEVEL      12
#endif

#define NO_SYS                      1
#define LWIP_SOCKET                 0
#define LWIP_NETCONN                0
// MEM_LIBC_MALLOC is incompatible with the background architecture.
#define MEM_LIBC_MALLOC             0
#define MEM_ALIGNMENT               4
#if MM_PICO_MQTT_TLS_LEVEL > 0
#define MEM_SIZE                    16000
#define PBUF_POOL_SIZE              32
#else
#define MEM_SIZE                    8000
#define PBUF_POOL_SIZE              24
#endif
#define MEMP_NUM_TCP_SEG            32
#define MEMP_NUM_ARP_QUEUE          10
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    1
#define TCP_MSS                     1460
#if MM_PICO_MQTT_TLS_LEVEL > 0
// At least 16384 bytes (MBEDTLS_SSL_IN_CONTENT_LEN), so a full TLS record
// flight can arrive without stalling decryption on TCP receive window credit.
#define TCP_WND                     (12 * TCP_MSS)
#else
#define TCP_WND                     (8 * TCP_MSS)
#endif
#define TCP_SND_BUF                 (8 * TCP_MSS)
#define TCP_SND_QUEUELEN            ((4 * (TCP_SND_BUF) + (TCP_MSS - 1)) / (TCP_MSS))
#define LWIP_NETIF_STATUS_CALLBACK  1
#define LWIP_NETIF_LINK_CALLBACK    1
#define LWIP_NETIF_HOSTNAME         1
#define LWIP_NETIF_TX_SINGLE_PBUF   1
#define LWIP_CHKSUM_ALGORITHM       3
#define LWIP_DHCP                   1
#define DHCP_DOES_ARP_CHECK         0
#define LWIP_DHCP_DOES_ACD_CHECK    0
#define LWIP_IPV4                   1
#define LWIP_TCP                    1
#define LWIP_UDP                    1
#define LWIP_DNS                    1
#define LWIP_TCP_KEEPALIVE          1
#if MM_PICO_MQTT_TLS_LEVEL > 0
#define LWIP_ALTCP                  1
#define LWIP_ALTCP_TLS              1
#define LWIP_ALTCP_TLS_MBEDTLS      1
#define ALTCP_MBEDTLS_AUTHMODE      MBEDTLS_SSL_VERIFY_REQUIRED
#else
#define LWIP_ALTCP                  0
#define LWIP_ALTCP_TLS              0
#define LWIP_ALTCP_TLS_MBEDTLS      0
#endif
#define MEM_STATS                   0
#define SYS_STATS                   0
#define MEMP_STATS                  0
#define LINK_STATS                  0
#define LWIP_STATS                  0

// The MQTT client's own timer.
#define MEMP_NUM_SYS_TIMEOUT        (LWIP_NUM_SYS_TIMEOUT_INTERNAL + 1)

// The output ring must hold the largest PUBLISH mm.mqtt allows (512 bytes of
// payload, a 128-byte topic, and headers) with room to queue a few more; the
// variable header buffer must hold an incoming 128-byte topic.
#define MQTT_OUTPUT_RINGBUF_SIZE    2048
#define MQTT_VAR_HEADER_BUFFER_LEN  256
#define MQTT_REQ_MAX_IN_FLIGHT      8

#endif
