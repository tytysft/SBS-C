#include "socket.h"
#include "storage.h"
#include "web.h"
#include <string.h>
#include <stdlib.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "lwip/sockets.h"

#define TCP_RX_SIZE 6144

static void tcp_write_cb(void *ctx, const char *data, size_t len) {
    int sock = *(int *)ctx;
    size_t sent = 0;
    while (sent < len) {
        int w = send(sock, data + sent, len - sent, 0);
        if (w <= 0) break;
        sent += (size_t)w;
    }
}

static size_t get_content_length(const char *hdr) {
    const char *p = strstr(hdr, "Content-Length:");
    if (!p) p = strstr(hdr, "content-length:");
    if (!p) return 0;
    return (size_t)atoi(p + 15);
}

static void wifi_init_ap(void) {
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = "SBS-Config",
            .ssid_len = 10,
            .channel = 1,
            .max_connection = 2,
            .authmode = WIFI_AUTH_WPA2_PSK
        }
    };
    strncpy((char *)ap_cfg.ap.password, g_cfg.ap_pass, sizeof(ap_cfg.ap.password) - 1);

    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    esp_wifi_start();
}

static void socket_task(void *arg) {
    (void)arg;
    wifi_init_ap();

    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(80)
    };
    bind(srv, (struct sockaddr *)&addr, sizeof(addr));
    listen(srv, 2);

    static char rx_buf[TCP_RX_SIZE];

    while (1) {
        int client = accept(srv, NULL, NULL);
        if (client < 0) continue;

        struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        size_t pos = 0;
        while (pos < sizeof(rx_buf) - 1) {
            int r = recv(client, rx_buf + pos, sizeof(rx_buf) - 1 - pos, 0);
            if (r <= 0) break;
            pos += (size_t)r;
            *(rx_buf + pos) = '\0';

            char *hdr_end = strstr(rx_buf, "\r\n\r\n");
            if (hdr_end) {
                size_t hdr_len = (size_t)(hdr_end - rx_buf) + 4;
                size_t body_len = get_content_length(rx_buf);
                if (pos >= hdr_len + body_len) break;
            }
        }

        if (pos > 0) {
            web_handle_http(rx_buf, tcp_write_cb, &client);
        }
        close(client);
    }
}

void socket_start(void) {
    xTaskCreate(socket_task, "http", 4096, NULL, 5, NULL);
}
