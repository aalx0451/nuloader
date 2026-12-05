#include <hw_regs.h>
#include <io.h>
#include <pmgr.h>
#include <pmu.h>
#include <timer.h>

#include <stdint.h>

constexpr uint32_t POLL_INTERVAL_US = 1'000u;
constexpr uint32_t HOLD_REBOOT_MS = 500u;

[[noreturn]] void nuloader_main(void);

[[noreturn]] void nuloader_main(void)
{
    io_init();

    puts("hello, world!\n");
    puts("Vol-:         turn off screen");
    puts("Vol+:         turn on screen");
    puts("Power (hold): reboot to host OS");

    io_set_backlight(true, PMU_BL_LEVEL_MAX);

    auto bl_on = true;
    btn_wait_release(BTN_POWER);

    auto hold_ms = 0u;
    for (;;) {
        if (btn_pressed(BTN_VOL_UP) && !bl_on) {
            io_set_backlight(true, PMU_BL_LEVEL_MAX);
            bl_on = true;
        } else if (btn_pressed(BTN_VOL_DOWN) && bl_on) {
            io_set_backlight(false, 0u);
            bl_on = false;
        }

        timer_delay_us(POLL_INTERVAL_US);

        if (btn_pressed(BTN_POWER)) {
            hold_ms++;
            if (hold_ms >= HOLD_REBOOT_MS) {
                break;
            }
        } else {
            hold_ms = 0u;
        }
    }

    io_reboot();
}
