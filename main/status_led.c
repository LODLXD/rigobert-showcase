#include "status_led.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

#define LED_TICK_MS 20

static int                    s_gpio = -1;
static status_led_getter_t    s_getter;
static volatile led_pattern_t s_pattern = LED_PATTERN_FLASH;
static volatile bool          s_on;

static void led_task(void *arg)
{
    (void)arg;
    esp_task_wdt_add(NULL);

    op_mode_t mode = MODE_MANUAL;
    TickType_t last_wake = xTaskGetTickCount();

    while (1) {
        op_mode_t now;
        if (s_getter(&now)) {
            mode = now;
        }
        led_pattern_t pattern = led_pattern_for_mode(mode);
        bool on = led_pattern_level(pattern, (uint32_t)(esp_timer_get_time() / 1000));

        s_pattern = pattern;
        s_on      = on;
        gpio_set_level((gpio_num_t)s_gpio, on ? 1 : 0);

        esp_task_wdt_reset();
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(LED_TICK_MS));
    }
}

void status_led_start(int gpio, status_led_getter_t getter)
{
    s_gpio   = gpio;
    s_getter = getter;
    // Prioritaet 10: ueber Webserver/Zeitplan, unter WLAN/TCP-Stack. Kern 0 -
    // der Motor laeuft auf Kern 1 und wird dadurch nicht beeinflusst.
    xTaskCreatePinnedToCore(led_task, "system_led", 2560, NULL, 10, NULL, 0);
}

led_pattern_t status_led_pattern(void)
{
    return s_pattern;
}

bool status_led_is_on(void)
{
    return s_on;
}
