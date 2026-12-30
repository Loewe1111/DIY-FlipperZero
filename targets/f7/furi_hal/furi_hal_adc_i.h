/**
 * @file furi_hal_adc_i.h
 * ADC HAL API, internal: not part of the SDK
 */
#pragma once

#include <furi_hal_adc.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Acquire ADC handle, without waiting for another user
 *
 * @return     FuriHalAdcHandle pointer, NULL if the ADC is in use
 */
FuriHalAdcHandle* furi_hal_adc_try_acquire(void);

#ifdef __cplusplus
}
#endif
