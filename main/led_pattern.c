#include "led_pattern.h"

led_pattern_t led_pattern_for_mode(op_mode_t mode)
{
    switch (mode) {
    case MODE_AUTO:  return LED_PATTERN_ON;
    case MODE_FAULT: return LED_PATTERN_BLINK;
    default:         return LED_PATTERN_FLASH;
    }
}

bool led_pattern_level(led_pattern_t pattern, uint32_t t_ms)
{
    switch (pattern) {
    case LED_PATTERN_ON:
        return true;
    case LED_PATTERN_BLINK:
        return (t_ms / LED_BLINK_HALF_MS) % 2 == 0;
    case LED_PATTERN_FLASH:
    default:
        return t_ms % (LED_FLASH_ON_MS + LED_FLASH_OFF_MS) < LED_FLASH_ON_MS;
    }
}

const char *led_pattern_name(led_pattern_t pattern)
{
    switch (pattern) {
    case LED_PATTERN_ON:    return "on";
    case LED_PATTERN_BLINK: return "blink";
    default:                return "flash";
    }
}
