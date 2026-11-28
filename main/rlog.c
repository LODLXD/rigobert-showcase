#include "rlog.h"

#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

static const char *TAG = "rlog";

#define RLOG_PARTITION_SUBTYPE 0x40   // siehe partitions.csv
#define RLOG_PARTITION_LABEL   "rlog"
#define PENDING_MAX            96     // Puffer fuer noch nicht geschriebene Eintraege

static SemaphoreHandle_t s_mutex;        // RAM-Kopie + Puffer
static SemaphoreHandle_t s_flash_mutex;  // gehalten waehrend Flash-Zugriff ODER Motorfahrt
static TaskHandle_t      s_task;

static rlog_rec_t s_ram[RLOG_KEEP];      // Ringpuffer, neuester an s_ram_head-1
static size_t     s_ram_head;
static size_t     s_ram_count;

static rlog_rec_t s_pending[PENDING_MAX];
static size_t     s_pending_count;
static uint32_t   s_dropped;

static uint32_t   s_next_seq = 1;
static bool       s_persistent;
static rlog_ring_t s_ring;
static const esp_partition_t *s_part;

// ---- Flash-Zugriff fuer rlog_core ----

static int part_read(void *ctx, uint32_t off, void *buf, uint32_t len)
{
    return esp_partition_read((const esp_partition_t *)ctx, off, buf, len) == ESP_OK ? 0 : -1;
}

static int part_write(void *ctx, uint32_t off, const void *buf, uint32_t len)
{
    return esp_partition_write((const esp_partition_t *)ctx, off, buf, len) == ESP_OK ? 0 : -1;
}

static int part_erase(void *ctx, uint32_t off, uint32_t len)
{
    return esp_partition_erase_range((const esp_partition_t *)ctx, off, len) == ESP_OK ? 0 : -1;
}

// ---- RAM ----

static void ram_push_locked(const rlog_rec_t *rec)
{
    s_ram[s_ram_head] = *rec;
    s_ram_head = (s_ram_head + 1) % RLOG_KEEP;
    if (s_ram_count < RLOG_KEEP) {
        s_ram_count++;
    }
}

static void fill_time(rlog_rec_t *rec, int64_t at_us)
{
    int64_t now_us = esp_timer_get_time();
    rec->uptime_ms = (uint32_t)(at_us / 1000);

    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (tv.tv_sec < 1672531200) { // vor 2023: Uhr noch nicht per NTP gestellt
        rec->epoch_s  = 0;
        rec->epoch_ms = 0;
        return;
    }
    // Wanduhr zum Zeitpunkt at_us = jetzt minus (jetzt - at_us)
    int64_t wall_us = (int64_t)tv.tv_sec * 1000000 + tv.tv_usec - (now_us - at_us);
    rec->epoch_s  = (uint32_t)(wall_us / 1000000);
    rec->epoch_ms = (uint16_t)((wall_us / 1000) % 1000);
}

void rlog_add_at(int64_t uptime_us, rlog_event_t ev, uint8_t arg, int32_t value, int32_t value2)
{
    rlog_rec_t rec;
    memset(&rec, 0, sizeof(rec));
    fill_time(&rec, uptime_us);
    rec.event  = (uint8_t)ev;
    rec.arg    = arg;
    rec.value  = value;
    rec.value2 = value2;

    if (s_mutex == NULL) {
        return; // vor rlog_init()
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    rec.seq = s_next_seq++;
    ram_push_locked(&rec);
    if (s_persistent) {
        if (s_pending_count < PENDING_MAX) {
            s_pending[s_pending_count++] = rec;
        } else {
            s_dropped++;
        }
    }
    xSemaphoreGive(s_mutex);

    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}

void rlog_add(rlog_event_t ev, uint8_t arg, int32_t value, int32_t value2)
{
    rlog_add_at(esp_timer_get_time(), ev, arg, value, value2);
}

size_t rlog_copy_latest(rlog_rec_t *out, size_t max)
{
    if (s_mutex == NULL) {
        return 0;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    size_t n = s_ram_count < max ? s_ram_count : max;
    for (size_t i = 0; i < n; i++) {
        out[i] = s_ram[(s_ram_head + RLOG_KEEP - 1 - i) % RLOG_KEEP];
    }
    xSemaphoreGive(s_mutex);
    return n;
}

bool rlog_is_persistent(void)
{
    return s_persistent;
}

void rlog_set_motion(bool moving)
{
    if (s_flash_mutex == NULL) {
        return;
    }
    if (moving) {
        // Wartet, bis ein laufender Schreibvorgang fertig ist (hoechstens einige
        // hundert ms beim Loeschen eines Sektors).
        xSemaphoreTake(s_flash_mutex, portMAX_DELAY);
    } else {
        xSemaphoreGive(s_flash_mutex);
    }
}

// ---- Schreib-Task ----

static void flush_pending(void)
{
    static rlog_rec_t batch[PENDING_MAX];
    size_t n;
    uint32_t dropped;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    n = s_pending_count;
    memcpy(batch, s_pending, n * sizeof(rlog_rec_t));
    s_pending_count = 0;
    dropped = s_dropped;
    s_dropped = 0;
    xSemaphoreGive(s_mutex);

    for (size_t i = 0; i < n; i++) {
        if (rlog_ring_append(&s_ring, &batch[i]) != 0) {
            ESP_LOGW(TAG, "Log-Eintrag %u konnte nicht geschrieben werden", (unsigned)batch[i].seq);
        }
        esp_task_wdt_reset();
    }
    if (dropped > 0) {
        rlog_add(EV_LOG_DROPPED, 0, (int32_t)dropped, 0);
    }
}

static void rlog_task(void *arg)
{
    (void)arg;
    esp_task_wdt_add(NULL);

    while (1) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        esp_task_wdt_reset();

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        bool have = s_pending_count > 0 || s_dropped > 0;
        xSemaphoreGive(s_mutex);
        if (!have) {
            continue;
        }

        // Nur schreiben, wenn der Motor steht (sonst wartet der Task hier kurz
        // mit Timeout und versucht es spaeter erneut).
        if (xSemaphoreTake(s_flash_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
            flush_pending();
            xSemaphoreGive(s_flash_mutex);
        }
    }
}

void rlog_init(void)
{
    s_mutex       = xSemaphoreCreateMutex();
    s_flash_mutex = xSemaphoreCreateMutex();

    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, RLOG_PARTITION_SUBTYPE, RLOG_PARTITION_LABEL);
    if (s_part == NULL) {
        ESP_LOGW(TAG, "Keine Partition '%s' gefunden - das Protokoll wird nur im RAM gefuehrt "
                      "(Partitionstabelle mit 'idf.py flash' neu flashen, nicht nur 'app-flash')", RLOG_PARTITION_LABEL);
        return;
    }

    rlog_flash_t flash = {
        .ctx         = (void *)s_part,
        .size        = s_part->size - (s_part->size % 4096),
        .sector_size = 4096,
        .read        = part_read,
        .write       = part_write,
        .erase       = part_erase,
    };
    if (rlog_ring_open(&s_ring, &flash) != 0) {
        ESP_LOGW(TAG, "Partition '%s' unbrauchbar (%u Byte) - Protokoll nur im RAM", RLOG_PARTITION_LABEL, (unsigned)s_part->size);
        return;
    }

    // Die letzten Eintraege in die RAM-Kopie laden (aeltester zuerst einfuegen).
    static rlog_rec_t tmp[RLOG_KEEP];
    size_t n = rlog_ring_read_latest(&s_ring, tmp, RLOG_KEEP);
    for (size_t i = n; i > 0; i--) {
        ram_push_locked(&tmp[i - 1]);
    }
    s_next_seq   = s_ring.last_seq + 1;
    s_persistent = true;
    ESP_LOGI(TAG, "Protokoll: %u Eintraege geladen, naechste Nr. %u", (unsigned)n, (unsigned)s_next_seq);

    xTaskCreatePinnedToCore(rlog_task, "rlog_task", 3072, NULL, 2, &s_task, 0);
}
