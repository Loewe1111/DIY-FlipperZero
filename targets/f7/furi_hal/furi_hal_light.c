#include <core/common_defines.h>
#include <furi_hal_light.h>
#include <furi_hal_bus.h>
#include <furi_hal_cortex.h>
#include <furi_hal_gpio.h>
#include <furi_hal_interrupt.h>
#include <furi_hal_power.h>
#include <furi_hal_resources.h>

#include <stm32wbxx_ll_lptim.h>
#include <stm32wbxx_ll_rcc.h>

#include <furi.h>

/* DIY board: there is no LED driver (LP5562).
 *
 * Backlight: PE4, high is on. The pin has no timer output, so LPTIM2 interrupts switch it. LPTIM2 does not run in Stop2: deep sleep is blocked, but
 * only while the backlight is dimmed or fading. Fully on and off are static levels.
 *
 * Status LED: one addressable LED (WS2812B, SK6812 or similar) with its data input at PA13. It
 * keeps its color on its own, also in deep sleep and through a reset.
 */

#define LIGHT_BACKLIGHT_GPIO (&light_backlight_gpio)
#define LIGHT_LED_GPIO       (&gpio_swdio)

// LPTIM2 at 500kHz: 250Hz
#define LIGHT_PWM_PERIOD (2000)
// Shortest pulse and shortest pause, leaves time to handle the interrupts
#define LIGHT_PWM_MARGIN (40)
// Full range in 100ms, as the original
#define LIGHT_PWM_STEP   (LIGHT_PWM_PERIOD / 25)

// These LEDs are much brighter than the original one
#define LIGHT_LED_DIVIDER (4)
// Low time that makes the LED take over the data
#define LIGHT_LED_LATCH_US (300)

#define LIGHT_FULL_CLOCK_HZ (64000000)

typedef enum {
    LightLedRed,
    LightLedGreen,
    LightLedBlue,
    LightLedCount,
} LightLed;

typedef struct {
    // Timer and LED can be used: runs at full clock and interrupts are set up
    bool ready;

    volatile bool pwm_running;
    volatile uint16_t pwm_level;
    volatile uint16_t pwm_target;

    uint8_t led_value[LightLedCount];
    uint32_t led_sent;
    bool led_sent_valid;
    uint32_t led_timestamp;

    FuriTimer* blink_timer;
    Light blink_light;
    bool blink_active;
    bool blink_on;
    uint8_t blink_brightness;
    uint16_t blink_on_time;
    uint16_t blink_off_time;
} FuriHalLight;

static FuriHalLight furi_hal_light = {0};

static const GpioPin light_backlight_gpio = {.port = GPIOE, .pin = LL_GPIO_PIN_4};

/* Backlight */

static void furi_hal_light_pwm_stop(void) {
    // Hard reset, the only reliable way to stop it according to errata
    furi_hal_bus_reset(FuriHalBusLPTIM2);
    NVIC_ClearPendingIRQ(LPTIM2_IRQn);
    furi_hal_light.pwm_running = false;
    furi_hal_power_insomnia_exit();
}

static void furi_hal_light_pwm_isr(void* context) {
    UNUSED(context);

    const bool period_end = LL_LPTIM_IsActiveFlag_ARRM(LPTIM2);
    const bool pulse_end = LL_LPTIM_IsActiveFlag_CMPM(LPTIM2);
    if(period_end) LL_LPTIM_ClearFlag_ARRM(LPTIM2);
    if(pulse_end) LL_LPTIM_ClearFLAG_CMPM(LPTIM2);

    if(period_end) {
        const int32_t level = furi_hal_light.pwm_level;
        const int32_t target = furi_hal_light.pwm_target;

        int32_t next = target;
        if(target > level + LIGHT_PWM_STEP) {
            next = level + LIGHT_PWM_STEP;
        } else if(target < level - LIGHT_PWM_STEP) {
            next = level - LIGHT_PWM_STEP;
        }
        if(next != target) {
            next = CLAMP(next, LIGHT_PWM_PERIOD - LIGHT_PWM_MARGIN, LIGHT_PWM_MARGIN);
        }
        furi_hal_light.pwm_level = next;

        if(next == 0 || next == LIGHT_PWM_PERIOD) {
            furi_hal_gpio_write(LIGHT_BACKLIGHT_GPIO, next != 0);
            if(next == target) furi_hal_light_pwm_stop();
            return;
        }

        furi_hal_gpio_write(LIGHT_BACKLIGHT_GPIO, true);
        if(next != level) LL_LPTIM_SetCompare(LPTIM2, next);

        // Interrupt came so late that the pulse is over already
        uint32_t counter = LL_LPTIM_GetCounter(LPTIM2);
        while(counter != LL_LPTIM_GetCounter(LPTIM2)) {
            counter = LL_LPTIM_GetCounter(LPTIM2);
        }
        if(counter >= (uint32_t)next && counter != LIGHT_PWM_PERIOD - 1) {
            furi_hal_gpio_write(LIGHT_BACKLIGHT_GPIO, false);
        }
    } else if(pulse_end && furi_hal_light.pwm_level < LIGHT_PWM_PERIOD) {
        furi_hal_gpio_write(LIGHT_BACKLIGHT_GPIO, false);
    }
}

static void furi_hal_light_pwm_start(void) {
    furi_hal_power_insomnia_enter();
    furi_hal_light.pwm_running = true;

    furi_hal_bus_reset(FuriHalBusLPTIM2);
    LL_RCC_SetLPTIMClockSource(LL_RCC_LPTIM2_CLKSOURCE_PCLK1);
    LL_LPTIM_SetPrescaler(LPTIM2, LL_LPTIM_PRESCALER_DIV128);
    LL_LPTIM_EnableIT_ARRM(LPTIM2);
    LL_LPTIM_EnableIT_CMPM(LPTIM2);
    LL_LPTIM_Enable(LPTIM2);
    LL_LPTIM_SetAutoReload(LPTIM2, LIGHT_PWM_PERIOD - 1);
    // Takes a few clocks to arrive in the timer
    FuriHalCortexTimer timeout = furi_hal_cortex_timer_get(100);
    while(!LL_LPTIM_IsActiveFlag_ARROK(LPTIM2) && !furi_hal_cortex_timer_is_expired(timeout))
        ;
    LL_LPTIM_StartCounter(LPTIM2, LL_LPTIM_OPERATING_MODE_CONTINUOUS);
}

static void furi_hal_light_set_backlight(uint8_t value) {
    uint32_t target = (uint32_t)value * LIGHT_PWM_PERIOD / 0xFF;
    if(value != 0 && value != 0xFF) {
        target = CLAMP(
            target, (uint32_t)(LIGHT_PWM_PERIOD - LIGHT_PWM_MARGIN), (uint32_t)LIGHT_PWM_MARGIN);
    }

    FURI_CRITICAL_ENTER();
    furi_hal_light.pwm_target = target;
    if(!furi_hal_light.ready) {
        furi_hal_light.pwm_level = target ? LIGHT_PWM_PERIOD : 0;
        furi_hal_gpio_write(LIGHT_BACKLIGHT_GPIO, target != 0);
    } else if(!furi_hal_light.pwm_running && furi_hal_light.pwm_level != target) {
        furi_hal_light_pwm_start();
    }
    FURI_CRITICAL_EXIT();
}

/* Status LED */

// Bits are told apart by the length of the pulse: 0 is 0.3us, 1 is 0.7us, 1.25us per bit
static void furi_hal_light_led_send(uint32_t grb) {
    volatile uint32_t* const bsrr = &LIGHT_LED_GPIO->port->BSRR;
    const uint32_t set = LIGHT_LED_GPIO->pin;
    const uint32_t reset = set << 16;

    for(uint32_t mask = 1UL << 23; mask; mask >>= 1) {
        // The loops below need up to 10 cycles more
        const uint32_t pulse = (grb & mask) ? 40 : 14;
        const uint32_t start = DWT->CYCCNT;
        *bsrr = set;
        while(DWT->CYCCNT - start < pulse)
            ;
        *bsrr = reset;
        while(DWT->CYCCNT - start < 74)
            ;
    }
}

static uint32_t furi_hal_light_led_get(LightLed led, Light light) {
    uint32_t value = furi_hal_light.led_value[led];
    if(furi_hal_light.blink_active && (furi_hal_light.blink_light & light)) {
        value = furi_hal_light.blink_on ? furi_hal_light.blink_brightness : 0;
    }
    return (value + LIGHT_LED_DIVIDER - 1) / LIGHT_LED_DIVIDER;
}

static void furi_hal_light_led_latch_wait(void) {
    const uint32_t latch = LIGHT_LED_LATCH_US * (LIGHT_FULL_CLOCK_HZ / 1000000);
    while(DWT->CYCCNT - furi_hal_light.led_timestamp < latch)
        ;
}

static void furi_hal_light_led_update(void) {
    // Usually all of the waiting is done here, with interrupts enabled
    if(furi_hal_light.ready) furi_hal_light_led_latch_wait();

    FURI_CRITICAL_ENTER();
    const uint32_t grb = (furi_hal_light_led_get(LightLedGreen, LightGreen) << 16) |
                         (furi_hal_light_led_get(LightLedRed, LightRed) << 8) |
                         furi_hal_light_led_get(LightLedBlue, LightBlue);

    // The bit timing needs the full clock: before that, only the values are stored
    if(furi_hal_light.ready && SystemCoreClock == LIGHT_FULL_CLOCK_HZ &&
       !(furi_hal_light.led_sent_valid && furi_hal_light.led_sent == grb)) {
        furi_hal_light_led_latch_wait();
        furi_hal_light_led_send(grb);
        furi_hal_light.led_timestamp = DWT->CYCCNT;
        furi_hal_light.led_sent = grb;
        furi_hal_light.led_sent_valid = true;
    }
    FURI_CRITICAL_EXIT();
}

static void furi_hal_light_blink_timer_callback(void* context) {
    UNUSED(context);

    uint32_t next = 0;
    FURI_CRITICAL_ENTER();
    if(furi_hal_light.blink_active) {
        furi_hal_light.blink_on = !furi_hal_light.blink_on;
        next = furi_hal_light.blink_on ? furi_hal_light.blink_on_time :
                                         furi_hal_light.blink_off_time;
    }
    FURI_CRITICAL_EXIT();

    if(next) {
        furi_hal_light_led_update();
        furi_timer_start(furi_hal_light.blink_timer, furi_ms_to_ticks(next));
    }
}

/* API */

// Called twice: right after reset, and again when clocks and interrupts are set up
void furi_hal_light_init(void) {
    furi_hal_gpio_write(LIGHT_BACKLIGHT_GPIO, false);
    furi_hal_gpio_init_simple(LIGHT_BACKLIGHT_GPIO, GpioModeOutputPushPull);
    furi_hal_gpio_write(LIGHT_LED_GPIO, false);
    furi_hal_gpio_init(LIGHT_LED_GPIO, GpioModeOutputPushPull, GpioPullNo, GpioSpeedHigh);

    furi_hal_light.pwm_level = 0;
    furi_hal_light.pwm_target = 0;
    for(size_t i = 0; i < LightLedCount; i++) {
        furi_hal_light.led_value[i] = 0;
    }

    if(!furi_hal_light.ready && SystemCoreClock == LIGHT_FULL_CLOCK_HZ) {
        furi_hal_bus_enable(FuriHalBusLPTIM2);
        furi_hal_interrupt_set_isr(FuriHalInterruptIdLpTim2, furi_hal_light_pwm_isr, NULL);
        furi_hal_light.led_timestamp = DWT->CYCCNT;
        furi_hal_light.ready = true;
    }

    furi_hal_light_led_update();
}

void furi_hal_light_set(Light light, uint8_t value) {
    if(light & LightBacklight) furi_hal_light_set_backlight(value);

    if(light & (LightRed | LightGreen | LightBlue)) {
        if(light & LightRed) furi_hal_light.led_value[LightLedRed] = value;
        if(light & LightGreen) furi_hal_light.led_value[LightLedGreen] = value;
        if(light & LightBlue) furi_hal_light.led_value[LightLedBlue] = value;
        furi_hal_light_led_update();
    }
}

void furi_hal_light_blink_start(Light light, uint8_t brightness, uint16_t on_time, uint16_t period) {
    if(!furi_hal_light.blink_timer) {
        furi_hal_light.blink_timer =
            furi_timer_alloc(furi_hal_light_blink_timer_callback, FuriTimerTypeOnce, NULL);
    }

    on_time = MAX(on_time, 1U);

    FURI_CRITICAL_ENTER();
    furi_hal_light.blink_light = light;
    furi_hal_light.blink_brightness = brightness;
    furi_hal_light.blink_on_time = on_time;
    furi_hal_light.blink_off_time = period > on_time ? period - on_time : 1;
    furi_hal_light.blink_on = true;
    furi_hal_light.blink_active = true;
    FURI_CRITICAL_EXIT();

    furi_hal_light_led_update();
    furi_timer_start(furi_hal_light.blink_timer, furi_ms_to_ticks(on_time));
}

void furi_hal_light_blink_stop(void) {
    furi_hal_light.blink_active = false;
    if(furi_hal_light.blink_timer) furi_timer_stop(furi_hal_light.blink_timer);
    furi_hal_light_led_update();
}

void furi_hal_light_blink_set_color(Light light) {
    furi_hal_light.blink_light = light;
    furi_hal_light_led_update();
}

void furi_hal_light_sequence(const char* sequence) {
    do {
        if(*sequence == 'R') {
            furi_hal_light_set(LightRed, 0xFF);
        } else if(*sequence == 'r') {
            furi_hal_light_set(LightRed, 0x00);
        } else if(*sequence == 'G') {
            furi_hal_light_set(LightGreen, 0xFF);
        } else if(*sequence == 'g') {
            furi_hal_light_set(LightGreen, 0x00);
        } else if(*sequence == 'B') {
            furi_hal_light_set(LightBlue, 0xFF);
        } else if(*sequence == 'b') {
            furi_hal_light_set(LightBlue, 0x00);
        } else if(*sequence == 'W') {
            furi_hal_light_set(LightBacklight, 0xFF);
        } else if(*sequence == 'w') {
            furi_hal_light_set(LightBacklight, 0x00);
        } else if(*sequence == '.') {
            furi_delay_ms(250);
        } else if(*sequence == '-') {
            furi_delay_ms(500);
        }
        sequence++;
    } while(*sequence != 0);
}
