#include <gpio.h>
#include <hw_regs.h>
#include <i2c.h>
#include <pmu.h>
#include <timer.h>
#include <wdt.h>

#include <stdbool.h>
#include <stdint.h>

constexpr uint32_t POLL_INTERVAL_US = 1'000u;
constexpr uint32_t HOLD_REBOOT_MS = 500u;

[[noreturn]] void nuloader_main(void);

static void startup_blink(void)
{
    pmu_backlight_set(true, PMU_BL_LEVEL_MAX);
    timer_delay_us(250'000u);
    pmu_backlight_set(false, 0u);
    timer_delay_us(200'000u);
    pmu_backlight_set(true, PMU_BL_LEVEL_MAX);
}

[[noreturn]] void nuloader_main(void)
{
    gpio_cfg_input(GPIO_PIN_HOLD);
    gpio_cfg_input(GPIO_PIN_VOLUP);
    gpio_cfg_input(GPIO_PIN_VOLDOWN);

    i2c0_init();
    startup_blink();

    auto bl_on = true;

    while (gpio_read_active_low(GPIO_PIN_HOLD)) {
        timer_delay_us(POLL_INTERVAL_US);
    }

    auto hold_ms = 0u;
    for (;;) {
        if (gpio_read_active_low(GPIO_PIN_VOLUP) && !bl_on) {
            pmu_backlight_set(true, PMU_BL_LEVEL_MAX);
            bl_on = true;
        } else if (gpio_read_active_low(GPIO_PIN_VOLDOWN) && bl_on) {
            pmu_backlight_set(false, 0u);
            bl_on = false;
        }

        timer_delay_us(POLL_INTERVAL_US);

        if (gpio_read_active_low(GPIO_PIN_HOLD)) {
            hold_ms++;
            if (hold_ms >= HOLD_REBOOT_MS) {
                break;
            }
        } else {
            hold_ms = 0u;
        }
    }

    pmu_backlight_set(false, 0u);
    wdt_reboot();
}
