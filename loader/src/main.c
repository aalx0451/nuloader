#include <io.h>

constexpr uint32_t POLL_INTERVAL_US = 1'000u;
constexpr uint32_t HOLD_REBOOT_MS = 500u;

[[noreturn]] void nuloader_main(void);

[[noreturn]] void nuloader_main(void)
{
    io_init();
    io_set_backlight(true, IO_BL_LEVEL_MAX);

    puts("Welcome to nuloader!\n");
    printf("\x1b[1;33mVol-\x1b[0m:         turn off screen\n"
           "\x1b[1;32mVol+\x1b[0m:         turn on screen\n"
           "\x1b[1;31mPower (hold)\x1b[0m: reboot to host OS\n\n");

    uint64_t t0 = io_uptime_ms();
    if (io_fs_init()) {
        uint64_t dt = io_uptime_ms() - t0;
        fs_info_t info;
        if (io_fs_info(&info)) {
            printf("\x1b[1;32m[fs] mounted '%s'\x1b[0m in %llu ms\n\n",
                   info.volume_name,
                   (unsigned long long)dt);
        }

        puts("\x1b[1;37m/:\x1b[0m");
        io_fs_ls("/");
        putc('\n');
    } else {
        puts("\x1b[1;31mio_fs_init() failed\x1b[0m");
    }

    btn_wait_release(BTN_POWER);

    auto hold_ms = 0u;
    for (;;) {
        if (btn_pressed(BTN_VOL_UP) && !io_backlight_on()) {
            io_set_backlight(true, IO_BL_LEVEL_MAX);
        } else if (btn_pressed(BTN_VOL_DOWN) && io_backlight_on()) {
            io_set_backlight(false, 0u);
        }

        io_delay_us(POLL_INTERVAL_US);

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
