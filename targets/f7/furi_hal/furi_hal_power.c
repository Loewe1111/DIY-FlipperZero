#include "furi_hal_power_i.h"
#include "furi_hal_adc_i.h"
#include <furi_hal_power.h>
#include <furi_hal_clock.h>
#include <furi_hal_bt.h>
#include <furi_hal_resources.h>
#include <furi_hal_cortex.h>
#include <furi_hal_serial_control.h>
#include <furi_hal_rtc.h>
#include <furi_hal_debug.h>
#include <furi_hal_light.h>

#include <stm32wbxx_ll_rcc.h>
#include <stm32wbxx_ll_pwr.h>
#include <stm32wbxx_ll_hsem.h>
#include <stm32wbxx_ll_cortex.h>
#include <stm32wbxx_ll_gpio.h>

#include <hsem_map.h>

#include <furi.h>

#define TAG "FuriHalPower"

/* DIY board: there is no charger and no fuel gauge. The voltage of a single LiPo cell can be
 * measured with an optional divider: battery plus - 100k - PA2 - 100k - GND, 100nF from PA2 to GND.
 * Without the divider the values of a full battery are reported, to keep apps and the updater
 * working. */
#define DIY_BATTERY_PCT      (100)
#define DIY_BATTERY_VOLTAGE  (4.2f)
#define DIY_BATTERY_DIVIDER  (2.0f)
#define DIY_BATTERY_CHANNEL  (FuriHalAdcChannel7)
#define DIY_BATTERY_PERIOD   (5000)
// Below this voltage at the pulled down pin (mV) there is no divider, or no battery
#define DIY_BATTERY_PRESENT  (250.0f)
#define DIY_BATTERY_CAPACITY (2100)
#define DIY_TEMPERATURE      (25.0f)

#ifndef FURI_HAL_POWER_DEBUG_WFI_GPIO
#define FURI_HAL_POWER_DEBUG_WFI_GPIO (&gpio_ext_pb2)
#endif

#ifndef FURI_HAL_POWER_DEBUG_STOP_GPIO
#define FURI_HAL_POWER_DEBUG_STOP_GPIO (&gpio_ext_pc3)
#endif

#ifndef FURI_HAL_POWER_STOP_MODE
#define FURI_HAL_POWER_STOP_MODE (LL_PWR_MODE_STOP2)
#endif

typedef struct {
    volatile uint8_t insomnia;
    volatile uint8_t suppress_charge;

    bool otg_enabled;

    bool battery_measured;
    uint32_t battery_tick;
    float battery_voltage;
    uint8_t battery_pct;
} FuriHalPower;

static volatile FuriHalPower furi_hal_power = {
    .insomnia = 0,
    .suppress_charge = 0,
    .otg_enabled = false,
    .battery_measured = false,
    .battery_tick = 0,
    .battery_voltage = DIY_BATTERY_VOLTAGE,
    .battery_pct = DIY_BATTERY_PCT,
};

static const GpioPin furi_hal_power_battery_gpio = {.port = GPIOA, .pin = LL_GPIO_PIN_2};

// Typical discharge curve of a LiPo cell under light load
static const struct {
    float voltage;
    float pct;
} furi_hal_power_battery_curve[] = {
    {4.18f, 100},
    {4.10f, 90},
    {4.02f, 80},
    {3.95f, 70},
    {3.87f, 60},
    {3.84f, 50},
    {3.80f, 40},
    {3.77f, 30},
    {3.73f, 20},
    {3.69f, 10},
    {3.61f, 5},
    {3.30f, 0},
};

void furi_hal_power_init(void) {
#ifdef FURI_HAL_POWER_DEBUG
    furi_hal_gpio_init_simple(FURI_HAL_POWER_DEBUG_WFI_GPIO, GpioModeOutputPushPull);
    furi_hal_gpio_init_simple(FURI_HAL_POWER_DEBUG_STOP_GPIO, GpioModeOutputPushPull);
    furi_hal_gpio_write(FURI_HAL_POWER_DEBUG_WFI_GPIO, 0);
    furi_hal_gpio_write(FURI_HAL_POWER_DEBUG_STOP_GPIO, 0);
#endif

    LL_PWR_SetRegulVoltageScaling(LL_PWR_REGU_VOLTAGE_SCALE1);
    LL_PWR_SMPS_SetMode(LL_PWR_SMPS_STEP_DOWN);

    LL_PWR_SetPowerMode(FURI_HAL_POWER_STOP_MODE);
    LL_C2_PWR_SetPowerMode(FURI_HAL_POWER_STOP_MODE);

#if FURI_HAL_POWER_STOP_MODE == LL_PWR_MODE_STOP0
    LL_RCC_HSI_EnableInStopMode(); // Ensure that MR is capable of work in STOP0
#endif

    FURI_LOG_I(TAG, "Init OK");
}

bool furi_hal_power_gauge_is_ok(void) {
    return true;
}

bool furi_hal_power_is_shutdown_requested(void) {
    return false;
}

uint16_t furi_hal_power_insomnia_level(void) {
    return furi_hal_power.insomnia;
}

void furi_hal_power_insomnia_enter(void) {
    FURI_CRITICAL_ENTER();
    furi_check(furi_hal_power.insomnia < UINT8_MAX);
    furi_hal_power.insomnia++;
    FURI_CRITICAL_EXIT();
}

void furi_hal_power_insomnia_exit(void) {
    FURI_CRITICAL_ENTER();
    furi_check(furi_hal_power.insomnia > 0);
    furi_hal_power.insomnia--;
    FURI_CRITICAL_EXIT();
}

bool furi_hal_power_sleep_available(void) {
    return furi_hal_power.insomnia == 0;
}

static inline bool furi_hal_power_deep_sleep_available(void) {
    return furi_hal_bt_is_alive() && !furi_hal_rtc_is_flag_set(FuriHalRtcFlagLegacySleep) &&
           !furi_hal_debug_is_gdb_session_active();
}

static inline void furi_hal_power_light_sleep(void) {
#ifdef FURI_HAL_POWER_DEBUG
    furi_hal_gpio_write(FURI_HAL_POWER_DEBUG_WFI_GPIO, 1);
#endif
    __WFI();
#ifdef FURI_HAL_POWER_DEBUG
    furi_hal_gpio_write(FURI_HAL_POWER_DEBUG_WFI_GPIO, 0);
#endif
}

static inline void furi_hal_power_suspend_aux_periphs(void) {
    // Disable USART
    furi_hal_serial_control_suspend();
}

static inline void furi_hal_power_resume_aux_periphs(void) {
    // Re-enable USART
    furi_hal_serial_control_resume();
}

static inline void furi_hal_power_deep_sleep(void) {
    furi_hal_power_suspend_aux_periphs();

    if(!furi_hal_clock_switch_pll2hse()) {
        // Hello core2 my old friend
        return;
    }

    while(LL_HSEM_1StepLock(HSEM, CFG_HW_RCC_SEMID))
        ;

    if(!LL_HSEM_1StepLock(HSEM, CFG_HW_ENTRY_STOP_MODE_SEMID)) {
        if(LL_PWR_IsActiveFlag_C2DS() || LL_PWR_IsActiveFlag_C2SB()) {
            // Release ENTRY_STOP_MODE semaphore
            LL_HSEM_ReleaseLock(HSEM, CFG_HW_ENTRY_STOP_MODE_SEMID, 0);

            // The switch on HSI before entering Stop Mode is required
            furi_hal_clock_switch_hse2hsi();
        }
    } else {
        /**
         * The switch on HSI before entering Stop Mode is required 
         */
        furi_hal_clock_switch_hse2hsi();
    }

    /* Release RCC semaphore */
    LL_HSEM_ReleaseLock(HSEM, CFG_HW_RCC_SEMID, 0);

    // Prepare deep sleep
    LL_LPM_EnableDeepSleep();

#if defined(__CC_ARM)
    // Force store operations
    __force_stores();
#endif

#ifdef FURI_HAL_POWER_DEBUG
    furi_hal_gpio_write(FURI_HAL_POWER_DEBUG_STOP_GPIO, 1);
#endif
    __WFI();
#ifdef FURI_HAL_POWER_DEBUG
    furi_hal_gpio_write(FURI_HAL_POWER_DEBUG_STOP_GPIO, 0);
#endif

    LL_LPM_EnableSleep();

    /* Release ENTRY_STOP_MODE semaphore */
    LL_HSEM_ReleaseLock(HSEM, CFG_HW_ENTRY_STOP_MODE_SEMID, 0);

    while(LL_HSEM_1StepLock(HSEM, CFG_HW_RCC_SEMID))
        ;

    if(LL_RCC_GetSysClkSource() == LL_RCC_SYS_CLKSOURCE_STATUS_HSI) {
        furi_hal_clock_switch_hsi2hse();
    } else {
        // Ensure that we are already on HSE
        furi_check(LL_RCC_GetSysClkSource() == LL_RCC_SYS_CLKSOURCE_STATUS_HSE);
    }

    LL_HSEM_ReleaseLock(HSEM, CFG_HW_RCC_SEMID, 0);

    furi_check(furi_hal_clock_switch_hse2pll());

    furi_hal_power_resume_aux_periphs();
    furi_hal_rtc_sync_shadow();
}

void furi_hal_power_sleep(void) {
    if(furi_hal_power_deep_sleep_available()) {
        furi_hal_power_deep_sleep();
    } else {
        furi_hal_power_light_sleep();
    }
}

static float furi_hal_power_battery_voltage_to_pct(float voltage) {
    if(voltage >= furi_hal_power_battery_curve[0].voltage) return 100.0f;

    for(size_t i = 1; i < COUNT_OF(furi_hal_power_battery_curve); i++) {
        const float low = furi_hal_power_battery_curve[i].voltage;
        const float low_pct = furi_hal_power_battery_curve[i].pct;
        if(voltage >= low) {
            const float high = furi_hal_power_battery_curve[i - 1].voltage;
            const float high_pct = furi_hal_power_battery_curve[i - 1].pct;
            return low_pct + (voltage - low) * (high_pct - low_pct) / (high - low);
        }
    }

    return 0.0f;
}

void furi_hal_power_battery_update(void) {
    const uint32_t tick = furi_get_tick();
    if(furi_hal_power.battery_tick &&
       (tick - furi_hal_power.battery_tick) < furi_ms_to_ticks(DIY_BATTERY_PERIOD)) {
        return;
    }

    // An app is using the ADC: keep the last values and try again on the next call
    FuriHalAdcHandle* adc = furi_hal_adc_try_acquire();
    if(!adc) return;
    furi_hal_power.battery_tick = MAX(tick, 1UL);

    furi_hal_adc_configure_ex(
        adc,
        FuriHalAdcScale2500,
        FuriHalAdcClockSync64,
        FuriHalAdcOversample16,
        FuriHalAdcSamplingtime640_5);

    // An open pin would float and show anything. The internal pull down empties it, but can only
    // lower the voltage of a connected divider.
    const GpioPin* gpio = &furi_hal_power_battery_gpio;
    furi_hal_gpio_init(gpio, GpioModeInput, GpioPullDown, GpioSpeedLow);
    furi_delay_ms(20);
    furi_hal_gpio_init(gpio, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    float pin_mv =
        furi_hal_adc_convert_to_voltage(adc, furi_hal_adc_read(adc, DIY_BATTERY_CHANNEL));
    const bool present = pin_mv > DIY_BATTERY_PRESENT;

    if(present) {
        // 50k and 100nF: 5ms time constant
        furi_delay_ms(50);
        pin_mv = furi_hal_adc_convert_to_voltage(adc, furi_hal_adc_read(adc, DIY_BATTERY_CHANNEL));
    }

    furi_hal_adc_release(adc);

    if(!present) {
        furi_hal_power.battery_measured = false;
        furi_hal_power.battery_voltage = DIY_BATTERY_VOLTAGE;
        furi_hal_power.battery_pct = DIY_BATTERY_PCT;
        return;
    }

    float voltage = pin_mv * DIY_BATTERY_DIVIDER / 1000.0f;
    const bool first = !furi_hal_power.battery_measured;
    if(!first) {
        // Smooth out short load peaks
        voltage = furi_hal_power.battery_voltage + (voltage - furi_hal_power.battery_voltage) / 4;
    }

    const float pct = furi_hal_power_battery_voltage_to_pct(voltage);
    const float diff = pct - furi_hal_power.battery_pct;
    // Do not flicker between two neighbouring values
    if(first || diff >= 1.0f || diff <= -1.0f || pct <= 0.0f || pct >= 100.0f) {
        furi_hal_power.battery_pct = (uint8_t)(pct + 0.5f);
    }
    furi_hal_power.battery_voltage = voltage;
    furi_hal_power.battery_measured = true;
}

uint8_t furi_hal_power_get_pct(void) {
    return furi_hal_power.battery_pct;
}

uint8_t furi_hal_power_get_bat_health_pct(void) {
    return 100;
}

bool furi_hal_power_is_charging(void) {
    return false;
}

bool furi_hal_power_is_charging_done(void) {
    return false;
}

void furi_hal_power_shutdown(void) {
    furi_hal_power_off();
}

void furi_hal_power_off(void) {
    // There is no charger that could cut the power. Restart into the "off" state instead:
    // main() then puts the MCU to sleep before anything else is started, Back wakes it up.
    furi_hal_light_blink_stop();
    furi_hal_rtc_set_boot_mode(FuriHalRtcBootModeOff);
    furi_hal_power_reset();
}

FURI_NORETURN void furi_hal_power_reset(void) {
    // OK is wired to BOOT0: a reset while it is still held would start the ROM bootloader
    for(size_t i = 0; i < 3000 && furi_hal_gpio_read(&gpio_button_ok); i++) {
        furi_hal_cortex_delay_us(1000);
    }
    // The status LED would keep its color
    furi_hal_light_set(LightRed | LightGreen | LightBlue, 0);
    NVIC_SystemReset();
}

bool furi_hal_power_enable_otg(void) {
    // 5V can not be switched, only remember the request
    furi_hal_power.otg_enabled = true;
    return true;
}

void furi_hal_power_disable_otg(void) {
    furi_hal_power.otg_enabled = false;
}

bool furi_hal_power_is_otg_enabled(void) {
    return furi_hal_power.otg_enabled;
}

float furi_hal_power_get_battery_charge_voltage_limit(void) {
    return DIY_BATTERY_VOLTAGE;
}

void furi_hal_power_set_battery_charge_voltage_limit(float voltage) {
    UNUSED(voltage);
}

bool furi_hal_power_check_otg_fault(void) {
    return false;
}

void furi_hal_power_check_otg_status(void) {
}

uint32_t furi_hal_power_get_battery_remaining_capacity(void) {
    return DIY_BATTERY_CAPACITY * furi_hal_power.battery_pct / 100;
}

uint32_t furi_hal_power_get_battery_full_capacity(void) {
    return DIY_BATTERY_CAPACITY;
}

uint32_t furi_hal_power_get_battery_design_capacity(void) {
    return DIY_BATTERY_CAPACITY;
}

float furi_hal_power_get_battery_voltage(FuriHalPowerIC ic) {
    UNUSED(ic);
    return furi_hal_power.battery_voltage;
}

float furi_hal_power_get_battery_current(FuriHalPowerIC ic) {
    UNUSED(ic);
    return 0.0f;
}

float furi_hal_power_get_battery_temperature(FuriHalPowerIC ic) {
    UNUSED(ic);
    return DIY_TEMPERATURE;
}

float furi_hal_power_get_usb_voltage(void) {
    return 0.0f;
}

void furi_hal_power_enable_external_3_3v(void) {
    furi_hal_gpio_write(&gpio_periph_power, 1);
}

void furi_hal_power_disable_external_3_3v(void) {
    furi_hal_gpio_write(&gpio_periph_power, 0);
}

void furi_hal_power_suppress_charge_enter(void) {
    FURI_CRITICAL_ENTER();
    furi_hal_power.suppress_charge++;
    FURI_CRITICAL_EXIT();
}

void furi_hal_power_suppress_charge_exit(void) {
    FURI_CRITICAL_ENTER();
    furi_hal_power.suppress_charge--;
    FURI_CRITICAL_EXIT();
}

void furi_hal_power_info_get(PropertyValueCallback out, char sep, void* context) {
    furi_check(out);

    FuriString* value = furi_string_alloc();
    FuriString* key = furi_string_alloc();

    PropertyValueContext property_context = {
        .key = key, .value = value, .out = out, .sep = sep, .last = false, .context = context};

    if(sep == '.') {
        property_value_out(&property_context, NULL, 2, "format", "major", "2");
        property_value_out(&property_context, NULL, 2, "format", "minor", "1");
    } else {
        property_value_out(&property_context, NULL, 3, "power", "info", "major", "2");
        property_value_out(&property_context, NULL, 3, "power", "info", "minor", "1");
    }

    uint8_t charge = furi_hal_power_get_pct();
    property_value_out(&property_context, "%u", 2, "charge", "level", charge);

    const char* charge_state;
    if(furi_hal_power_is_charging()) {
        if((charge < 100) && (!furi_hal_power_is_charging_done())) {
            charge_state = "charging";
        } else {
            charge_state = "charged";
        }
    } else {
        charge_state = "discharging";
    }

    property_value_out(&property_context, NULL, 2, "charge", "state", charge_state);
    uint16_t charge_voltage_limit =
        (uint16_t)(furi_hal_power_get_battery_charge_voltage_limit() * 1000.f);
    property_value_out(
        &property_context, "%u", 3, "charge", "voltage", "limit", charge_voltage_limit);
    uint16_t voltage =
        (uint16_t)(furi_hal_power_get_battery_voltage(FuriHalPowerICFuelGauge) * 1000.f);
    property_value_out(&property_context, "%u", 2, "battery", "voltage", voltage);
    int16_t current =
        (int16_t)(furi_hal_power_get_battery_current(FuriHalPowerICFuelGauge) * 1000.f);
    property_value_out(&property_context, "%d", 2, "battery", "current", current);
    int16_t temperature = (int16_t)furi_hal_power_get_battery_temperature(FuriHalPowerICFuelGauge);
    property_value_out(&property_context, "%d", 2, "battery", "temp", temperature);
    property_value_out(
        &property_context, "%u", 2, "battery", "health", furi_hal_power_get_bat_health_pct());
    property_value_out(
        &property_context,
        "%lu",
        2,
        "capacity",
        "remain",
        furi_hal_power_get_battery_remaining_capacity());
    property_value_out(
        &property_context,
        "%lu",
        2,
        "capacity",
        "full",
        furi_hal_power_get_battery_full_capacity());
    property_context.last = true;
    property_value_out(
        &property_context,
        "%lu",
        2,
        "capacity",
        "design",
        furi_hal_power_get_battery_design_capacity());

    furi_string_free(key);
    furi_string_free(value);
}

void furi_hal_power_debug_get(PropertyValueCallback out, void* context) {
    furi_check(out);

    FuriString* value = furi_string_alloc();
    FuriString* key = furi_string_alloc();

    PropertyValueContext property_context = {
        .key = key, .value = value, .out = out, .sep = '.', .last = false, .context = context};

    // Power Debug version, there are no chips to report about
    property_value_out(&property_context, NULL, 2, "format", "major", "1");
    property_context.last = true;
    property_value_out(&property_context, NULL, 2, "format", "minor", "0");

    furi_string_free(key);
    furi_string_free(value);
}
