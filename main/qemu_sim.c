#include "qemu_sim.h"

#if CONFIG_HUEHNERKLAPPE_QEMU_TEST

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "status_led.h"

static const char *TAG = "qemu_sim";

#define SIM_TRAVEL 1500   // Vollschritte zwischen den Endschaltern

static volatile int32_t  s_pos;          // 0 = geschlossen, SIM_TRAVEL = offen
static volatile bool     s_moving;
static volatile bool     s_dir_open;
static volatile int32_t  s_start;
static volatile int64_t  s_start_us;
static volatile int32_t  s_speed;        // Vollschritte pro Sekunde
static volatile bool     s_jam;          // Klappe bewegt sich nicht (Blockade an der Startposition)
static volatile int32_t  s_stall = -1;   // Klappe klemmt unterwegs an dieser Position (-1 = nie)
static volatile bool     s_both;         // beide Endschalter melden (Verkabelungsfehler)
static volatile bool     s_hang;         // Motor-Task haengt sich auf (Watchdog-Test)

static int32_t current_pos(void)
{
    if (!s_moving || s_jam) {
        return s_pos;
    }
    // Die Klappe bewegt sich mit der eingestellten Reisegeschwindigkeit. Bewusst
    // nach Zeit und nicht nach gezaehlten Timer-Interrupts: deren Rate schwankt
    // im Emulator stark mit der Last des Rechners.
    int32_t moved = (int32_t)((esp_timer_get_time() - s_start_us) * s_speed / 1000000);
    int32_t p = s_dir_open ? s_start + moved : s_start - moved;
    if (s_stall >= 0) {
        // Klemmt unterwegs: kommt ueber die Klemmstelle nicht hinaus
        if (s_dir_open && s_start < s_stall && p > s_stall) {
            p = s_stall;
        } else if (!s_dir_open && s_start > s_stall && p < s_stall) {
            p = s_stall;
        }
    }
    if (p < 0) {
        p = 0;
    }
    if (p > SIM_TRAVEL) {
        p = SIM_TRAVEL;
    }
    return p;
}

static void save_pos(void)
{
    nvs_handle_t h;
    if (nvs_open("qemu_sim", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, "pos", s_pos);
        nvs_commit(h);
        nvs_close(h);
    }
}

void qemu_sim_init(void)
{
    nvs_handle_t h;
    int32_t p = 0;
    if (nvs_open("qemu_sim", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i32(h, "pos", &p);
        nvs_close(h);
    }
    s_pos = p;
    ESP_LOGW(TAG, "SIMULIERTE KLAPPE aktiv (Testbau), Position %d von %d", (int)s_pos, SIM_TRAVEL);
}

bool qemu_sim_switch(bool open_switch)
{
    if (s_both) {
        return true;
    }
    int32_t p = current_pos();
    return open_switch ? p >= SIM_TRAVEL : p <= 0;
}

void qemu_sim_motion_begin(bool open_dir, int32_t speed_sps)
{
    s_start    = s_pos;
    s_start_us = esp_timer_get_time();
    s_speed    = speed_sps > 0 ? speed_sps : 500;
    s_dir_open = open_dir;
    s_moving   = true;
}

void qemu_sim_motion_end(void)
{
    s_pos    = current_pos();
    s_moving = false;
    save_pos();
}

bool qemu_sim_hang_requested(void)
{
    return s_hang;
}

// ---- Ethernet (QEMU "open_eth") statt WLAN ----

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
    ESP_LOGI(TAG, "IP erhalten (Ethernet): " IPSTR, IP2STR(&ev->ip_info.ip));
}

void qemu_sim_net_init(void)
{
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.autonego_timeout_ms = 100;
    phy_config.reset_gpio_num = -1;

    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mac_config);
    esp_eth_phy_t *phy = esp_eth_phy_new_generic(&phy_config);
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t handle = NULL;
    ESP_ERROR_CHECK(esp_eth_driver_install(&config, &handle));

    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&netif_cfg);
    ESP_ERROR_CHECK(esp_netif_attach(netif, esp_eth_new_netif_glue(handle)));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &on_got_ip, NULL));
    ESP_ERROR_CHECK(esp_eth_start(handle));
}

// ---- POST /_sim: Testsituationen herstellen ----

static esp_err_t sim_handler(httpd_req_t *req)
{
    char buf[160] = {0};
    int len = req->content_len < sizeof(buf) - 1 ? req->content_len : sizeof(buf) - 1;
    if (len > 0 && httpd_req_recv(req, buf, len) <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Lesefehler");
    }
    cJSON *root = cJSON_Parse(buf);
    int led_ms = 0;
    if (root != NULL) {
        cJSON *it;
        if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "jam")))  s_jam  = cJSON_IsTrue(it);
        if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "both"))) s_both = cJSON_IsTrue(it);
        if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "hang"))) s_hang = cJSON_IsTrue(it);
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "pos"))) {
            s_pos = it->valueint;
            save_pos();
        }
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "stall"))) s_stall = it->valueint;
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "led_ms"))) led_ms = it->valueint;
        cJSON_Delete(root);
    }

    // LED abtasten: alle 10 ms den Pegel, den der LED-Task gerade ausgibt ("1"/"0")
    static char led[401];
    int n = 0;
    if (led_ms > 0) {
        n = led_ms / 10 > 400 ? 400 : led_ms / 10;
        for (int i = 0; i < n; i++) {
            led[i] = status_led_is_on() ? '1' : '0';
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    led[n] = '\0';

    static char out[520];
    snprintf(out, sizeof(out), "{\"pos\":%d,\"travel\":%d,\"jam\":%s,\"stall\":%d,\"led\":\"%s\"}",
             (int)current_pos(), SIM_TRAVEL, s_jam ? "true" : "false", (int)s_stall, led);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

void qemu_sim_register_http(httpd_handle_t server)
{
    httpd_uri_t uri = { .uri = "/_sim", .method = HTTP_POST, .handler = sim_handler, .user_ctx = NULL };
    httpd_register_uri_handler(server, &uri);
}

#endif
