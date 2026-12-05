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

    printf("\x1b[1;33mVol-\x1b[0m:         turn off screen\n"
           "\x1b[1;32mVol+\x1b[0m:         turn on screen\n"
           "\x1b[1;31mPower (hold)\x1b[0m: reboot to host OS\n\n");

    printf("\x1b[48;2;91;206;250m  "
           "\x1b[48;2;245;169;184m  "
           "\x1b[48;2;255;255;255m  "
           "\x1b[48;2;245;169;184m  "
           "\x1b[48;2;91;206;250m  "
           "\x1b[0m  \x1b[38;5;245m(here should be colors)\x1b[0m\n");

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
