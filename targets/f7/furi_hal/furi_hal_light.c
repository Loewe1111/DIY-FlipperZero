#include <core/common_defines.h>
#include <furi_hal_light.h>
#include <stdint.h>

// DIY board: there is no LED driver (LP5562), the backlight is wired to be always on.
// Talking to the missing chip would only cost a timeout per call.

void furi_hal_light_init(void) {
}

void furi_hal_light_set(Light light, uint8_t value) {
    UNUSED(light);
    UNUSED(value);
}

void furi_hal_light_blink_start(Light light, uint8_t brightness, uint16_t on_time, uint16_t period) {
    UNUSED(light);
    UNUSED(brightness);
    UNUSED(on_time);
    UNUSED(period);
}

void furi_hal_light_blink_stop(void) {
}

void furi_hal_light_blink_set_color(Light light) {
    UNUSED(light);
}

void furi_hal_light_sequence(const char* sequence) {
    UNUSED(sequence);
}
