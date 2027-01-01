#ifdef NUDFU
# include <dfu.h>
# include <io.h>
# include <mmu.h>

[[noreturn]] void nuloader_main();

[[noreturn]] void nuloader_main()
{
    mmu_init();
    io_init();
    io_set_backlight(true, IO_BL_LEVEL_MAX);

    for (;;)
        dfu_boot();
}
#else
# include <acm.h>
# include <boot.h>
# include <config.h>
# include <io.h>
# include <menu.h>
# include <mmu.h>

static loader_cfg_t g_cfg;
[[gnu::section(".noinit")]] static boot_entry_t g_entries[MAX_BOOT_ENTRIES];
static uint32_t g_entry_count;
static uint32_t g_default_idx;

static void boot_early_init()
{
    io_fs_init();
    config_load_all(&g_cfg, g_entries, MAX_BOOT_ENTRIES, &g_entry_count, &g_default_idx);
}

[[noreturn]] void nuloader_main();

[[noreturn]] void nuloader_main()
{
    mmu_init();
    io_init_with_work(boot_early_init);
    io_set_backlight(true, IO_BL_LEVEL_MAX);
    acm_start();

    btn_wait_release(BTN_POWER);

    uint32_t selected = g_default_idx;
    bool allow_autoboot = true;
    for (;;) {
        selected = menu_run(&g_cfg, g_entries, g_entry_count, selected, allow_autoboot);
        allow_autoboot = false;
        acm_stop();
        boot_execute(&g_entries[selected]);
        acm_start();
    }
}
#endif
