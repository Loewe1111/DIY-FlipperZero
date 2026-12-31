#include <furi.h>
#include <furi_hal.h>
#include <flipper.h>
#include <alt_boot.h>
#include <update_util/update_operation.h>

#include <stm32wbxx_ll_cortex.h>
#include <stm32wbxx_ll_exti.h>
#include <stm32wbxx_ll_pwr.h>

#define TAG "Main"

int32_t init_task(void* context) {
    UNUSED(context);

    // Flipper FURI HAL
    furi_hal_init();

    // Init flipper
    flipper_init();

    furi_background();

    return 0;
}

#ifndef FURI_RAM_EXEC
/* "Off" state of the DIY board, entered right after a reset: core2 and all modules are not started
 * yet and the display is kept in reset. Stop2 until Back is pressed, then a regular boot. */
FURI_NORETURN static void flipper_boot_off(void) {
    furi_hal_rtc_set_boot_mode(FuriHalRtcBootModeNormal);

    __disable_irq();
    __set_BASEPRI(0); // would keep the button from waking up WFI
    SysTick->CTRL = 0;
    for(size_t i = 0; i < COUNT_OF(NVIC->ICER); i++) {
        NVIC->ICER[i] = 0xFFFFFFFFU;
        NVIC->ICPR[i] = 0xFFFFFFFFU;
    }

    furi_hal_gpio_write(&gpio_display_rst_n, false);

    // Interrupts stay masked: the pending button interrupt only wakes up WFI
    furi_hal_gpio_init(&gpio_button_back, GpioModeInterruptFall, GpioPullUp, GpioSpeedLow);
    // Not done by the init: without it the line stays masked and the button can not wake up the MCU
    LL_EXTI_EnableIT_0_31(gpio_button_back.pin);
    NVIC_EnableIRQ(EXTI9_5_IRQn);

    LL_PWR_SetPowerMode(LL_PWR_MODE_STOP2);
    LL_C2_PWR_SetPowerMode(LL_PWR_MODE_SHUTDOWN);
    LL_LPM_EnableDeepSleep();

    while(true) {
        LL_EXTI_ClearFlag_0_31(gpio_button_back.pin);
        NVIC_ClearPendingIRQ(EXTI9_5_IRQn);
        __DSB();
        if(!furi_hal_gpio_read(&gpio_button_back)) break;
        __WFI();
    }

    furi_hal_power_reset();
}
#endif

int main(void) {
    // Initialize FURI layer
    furi_init();

    // Flipper critical FURI HAL
    furi_hal_init_early();

    FuriThread* main_thread = furi_thread_alloc_ex("InitSrv", 1024, init_task, NULL);
    furi_thread_set_priority(main_thread, FuriThreadPriorityInit);

#ifdef FURI_RAM_EXEC
    // Prevent entering sleep mode when executed from RAM
    furi_hal_power_insomnia_enter();
    furi_thread_start(main_thread);
#else
    furi_hal_light_sequence("RGB");

    // Delay is for button sampling
    furi_delay_ms(100);

    FuriHalRtcBootMode boot_mode = furi_hal_rtc_get_boot_mode();
    if(boot_mode == FuriHalRtcBootModeDfu || !furi_hal_gpio_read(&gpio_button_left)) {
        furi_hal_light_sequence("rgb WB");
        furi_hal_rtc_set_boot_mode(FuriHalRtcBootModeNormal);
        flipper_boot_dfu_exec();
        furi_hal_power_reset();
    } else if(boot_mode == FuriHalRtcBootModeOff) {
        flipper_boot_off();
    } else if(boot_mode == FuriHalRtcBootModeUpdate) {
        furi_hal_light_sequence("rgb BR");
        // Do update
        flipper_boot_update_exec();
        // if things go nice, we shouldn't reach this point.
        // But if we do, abandon to avoid bootloops
        furi_hal_rtc_set_boot_mode(FuriHalRtcBootModeNormal);
        furi_hal_power_reset();
    } else if(!furi_hal_gpio_read(&gpio_button_up)) {
        furi_hal_light_sequence("rgb WR");
        flipper_boot_recovery_exec();
        furi_hal_power_reset();
    } else {
        furi_hal_light_sequence("rgb G");
        furi_thread_start(main_thread);
    }
#endif

    // Run Kernel
    furi_run();

    furi_crash("Kernel is Dead");
}

void Error_Handler(void) {
    furi_crash("ErrorHandler");
}

void abort(void) {
    furi_crash("AbortHandler");
}
