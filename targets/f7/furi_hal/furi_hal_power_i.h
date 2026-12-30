/**
 * @file furi_hal_power_i.h
 * Power HAL API, internal: not part of the SDK
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/** Measure the battery voltage, at most once in a few seconds
 *
 * Blocks for up to 100ms when a measurement is due. To be called from the power service only,
 * everyone else gets the last result from the regular API.
 */
void furi_hal_power_battery_update(void);

#ifdef __cplusplus
}
#endif
