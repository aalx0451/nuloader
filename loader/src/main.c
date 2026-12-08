#include <boot.h>
#include <config.h>
#include <io.h>
#include <menu.h>
#include <mmu.h>

static loader_cfg_t g_cfg;
static boot_entry_t g_entries[MAX_BOOT_ENTRIES];

[[noreturn]] void nuloader_main(void);

void nuloader_main(void)
{
    mmu_init();
    io_init();
    io_set_backlight(true, IO_BL_LEVEL_MAX);

    btn_wait_release(BTN_POWER);

    (void)io_fs_init();

    uint32_t count = 0u;
    uint32_t default_idx = 0u;
    config_load_all(&g_cfg, g_entries, MAX_BOOT_ENTRIES, &count, &default_idx);

    uint32_t selected = default_idx;
    bool allow_autoboot = true;
    for (;;) {
        selected = menu_run(&g_cfg, g_entries, count, selected, allow_autoboot);
        allow_autoboot = false;
        (void)boot_execute(&g_entries[selected]);
    }
}
