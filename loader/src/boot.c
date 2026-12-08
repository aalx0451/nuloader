#include <boot.h>
#include <display.h>
#include <exec.h>
#include <hw_regs.h>
#include <io.h>

#include <stddefer.h>

constexpr uint32_t MAX_IMAGE_SIZE = 64u * 1024u * 1024u;
constexpr uint32_t READ_CHUNK_SIZE = 256u * 1024u;
constexpr uint32_t VRAM_SIZE = DISPLAY_STRIDE * DISPLAY_HEIGHT;

static void boot_error(const char *msg)
{
    io_set_color(0xffff'0000u, 0xff00'0000u);
    io_clear();
    printf("Boot error: %s\n\n", msg);
    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    puts("Press any button to return to menu...");
    (void)io_btn_wait_click();
}

static bool boot_load_file(const char *path, uint32_t dst_addr, uint32_t size)
{
    fs_file_t f;
    if (!io_fs_open(&f, path)) {
        boot_error("failed to open kernel file");
        return false;
    }
    defer io_fs_close(&f);

    uint8_t *out = (uint8_t *)(uintptr_t)dst_addr;
    uint32_t rem = size;
    while (rem > 0u) {
        uint32_t chunk = (rem > READ_CHUNK_SIZE) ? READ_CHUNK_SIZE : rem;
        uint32_t got = 0u;
        if (!io_fs_read(&f, out, chunk, &got) || got == 0u || got > chunk) {
            boot_error("disk read failed");
            return false;
        }
        out += got;
        rem -= got;
    }
    return true;
}

static bool boot_raw(const boot_entry_t *entry)
{
    if (!entry->has_load_addr) {
        boot_error("raw entry requires load_addr");
        return false;
    }

    uint64_t fsize64 = 0ull;
    if (!io_fs_file_size(entry->kernel, &fsize64) || fsize64 == 0ull || fsize64 > MAX_IMAGE_SIZE) {
        boot_error("kernel not found or invalid size");
        return false;
    }

    uint32_t size = (uint32_t)fsize64;
    uint32_t load_addr = entry->load_addr;
    uint32_t entry_addr = entry->has_entry_addr ? entry->entry_addr : load_addr;

    if (!exec_in_dram(load_addr, size)) {
        boot_error("load_addr outside DRAM");
        return false;
    }
    if (!exec_in_dram(entry_addr & ~1u, 2u)) {
        boot_error("entry_addr outside DRAM");
        return false;
    }
    if (((entry_addr & 1u) == 0u) && ((entry_addr & 3u) != 0u)) {
        boot_error("ARM entry_addr must be 4-byte aligned");
        return false;
    }

    if (exec_ranges_overlap(load_addr, size, (uint32_t)VRAM_BASE, VRAM_SIZE)) {
        boot_error("load_addr overlaps VRAM");
        return false;
    }

    uint32_t staging_addr = 0u;
    if (!exec_pick_staging(size, load_addr, size, &staging_addr)) {
        boot_error("no safe staging buffer in DRAM");
        return false;
    }

    uint32_t tramp_addr = 0u;
    if (!exec_pick_trampoline(load_addr, size, staging_addr, size, &tramp_addr)) {
        boot_error("no safe trampoline page in DRAM");
        return false;
    }

    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    io_clear();
    printf("Loading %s (%u bytes) -> 0x%08x...\n", entry->kernel, size, load_addr);

    if (!boot_load_file(entry->kernel, staging_addr, size)) {
        return false;
    }

    if (entry->quiesce_display) {
        io_set_backlight(false, 0u);
        display_quiesce();
    }

    exec_params_t params = {
        .dst = load_addr,
        .src = staging_addr,
        .len = size,
        .entry = entry_addr,
        .arg0 = 0u,
        .arg1 = 0u,
        .arg2 = 0u,
        .flags = EXEC_FLAG_DISABLE_CACHES,
    };
    exec_jump_relocated(&params, tramp_addr);
}

bool boot_execute(const boot_entry_t *entry)
{
    if (entry->type == BOOT_TYPE_REBOOT) {
        io_reboot();
    }
    if (entry->type == BOOT_TYPE_RAW) {
        return boot_raw(entry);
    }

    boot_error("unknown boot entry type");
    return false;
}
