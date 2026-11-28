#pragma once

// NUR FUER TESTS im ESP32-Emulator QEMU (CONFIG_HUEHNERKLAPPE_QEMU_TEST, siehe
// test/qemu/). Im normalen Build ist dieser Teil leer.
//
// QEMU hat weder WLAN noch Endschalter. Der Testbau nutzt deshalb das
// emulierte Ethernet und eine simulierte Klappe: Die Position folgt der Fahrzeit
// bei eingestellter Reisegeschwindigkeit, die Endschalter melden sich an den
// Enden. Ueber POST /_sim lassen sich Blockade und Defekte ausloesen. Neustarts
// testet test/qemu/e2e_test.py durch Aus- und Einschalten des Emulators
// (ein Software-Neustart laeuft in QEMU mit emulierter Netzwerkkarte nicht sauber).

#include "sdkconfig.h"

#if CONFIG_HUEHNERKLAPPE_QEMU_TEST

#include <stdbool.h>
#include <stdint.h>
#include "esp_http_server.h"

void qemu_sim_init(void);
bool qemu_sim_switch(bool open_switch);
void qemu_sim_motion_begin(bool open_dir, int32_t speed_sps);
void qemu_sim_motion_end(void);
bool qemu_sim_hang_requested(void);
void qemu_sim_net_init(void);
void qemu_sim_register_http(httpd_handle_t server);

#endif
