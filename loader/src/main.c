#include <display.h>
#include <gpio.h>
#include <hw_regs.h>
#include <i2c.h>
#include <pmu.h>
#include <timer.h>
#include <wdt.h>

#include <stdint.h>

constexpr uint32_t POLL_INTERVAL_US = 1'000u;
constexpr uint32_t HOLD_REBOOT_MS = 500u;
constexpr uint32_t RAINBOW_PERIOD_MS = 400u;

static constexpr uint32_t RAINBOW_COLORS[] = {
    0xffff'0000u, // red
    0xffff'7f00u, // orange
    0xffff'ff00u, // yellow
    0xff00'ff00u, // green
    0xff00'ffffu, // cyan
    0xff00'00ffu, // blue
    0xff8b'00ffu, // violet
};

[[noreturn]] void nuloader_main(void);

[[noreturn]] void nuloader_main(void)
{
    gpio_cfg_input(GPIO_PIN_HOLD);
    gpio_cfg_input(GPIO_PIN_VOLUP);
    gpio_cfg_input(GPIO_PIN_VOLDOWN);

    i2c0_init();
    pmu_backlight_set(false, 0u);

    display_init();
    display_clear(RAINBOW_COLORS[0]);
    pmu_backlight_set(true, PMU_BL_LEVEL_MAX);

    auto bl_on = true;

    while (gpio_read_active_low(GPIO_PIN_HOLD)) {
        timer_delay_us(POLL_INTERVAL_US);
    }

    auto hold_ms = 0u;
    auto color_ms = 0u;
    auto color_idx = 0u;
    constexpr uint32_t num_colors = sizeof(RAINBOW_COLORS) / sizeof(RAINBOW_COLORS[0]);

    for (;;) {
        if (gpio_read_active_low(GPIO_PIN_VOLUP) && !bl_on) {
            pmu_backlight_set(true, PMU_BL_LEVEL_MAX);
            bl_on = true;
        } else if (gpio_read_active_low(GPIO_PIN_VOLDOWN) && bl_on) {
            pmu_backlight_set(false, 0u);
            bl_on = false;
        }

        timer_delay_us(POLL_INTERVAL_US);

        color_ms++;
        if (color_ms >= RAINBOW_PERIOD_MS) {
            color_ms = 0u;
            color_idx = (color_idx + 1u) % num_colors;
            display_clear(RAINBOW_COLORS[color_idx]);
        }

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
    display_quiesce();
    wdt_reboot();
}
