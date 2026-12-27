#include <boot.h>
#include <devicetree.h>
#include <dfu.h>
#include <display.h>
#include <exec.h>
#include <hw_regs.h>
#include <io.h>
#include <macho.h>
#include <mmio.h>
#include <mmu.h>
#include <pmgr.h>
#include <usb.h>

#include <stddefer.h>
#include <string.h>

constexpr uint32_t MAX_IMAGE_SIZE = 64u * 1024u * 1024u;
constexpr uint32_t MAX_DT_SIZE = 2u * 1024u * 1024u;
constexpr uint32_t READ_CHUNK_SIZE = 256u * 1024u;
constexpr uint32_t DRAM_BASE = 0x8000'0000u;
constexpr uint32_t DRAM_END = 0xa000'0000u;
constexpr uint32_t PRAM_SIZE = 0x4000u;
constexpr uint32_t RESERVED_TOP_SIZE = DRAM_END - (uint32_t)VRAM_BASE;

constexpr uint16_t XNU_BOOT_ARGS_REV = 1u;
constexpr uint16_t XNU_BOOT_ARGS_VER = 0x12u;

constexpr uintptr_t AIC_BASE = 0x3f20'0000u;
constexpr uint32_t AIC_REG_INFO = 0x0004u;
constexpr uint32_t AIC_REG_CFG = 0x0010u;
constexpr uint32_t AIC_REG_IACK = 0x2004u;
constexpr uint32_t AIC_REG_IPI_CLR = 0x200cu;
constexpr uint32_t AIC_REG_TMR_CTRL = 0x2010u;
constexpr uint32_t AIC_REG_TMR_STAT = 0x2018u;
constexpr uint32_t AIC_REG_TMR_ST_CLR = 0x2020u;
constexpr uint32_t AIC_REG_TARGET_BASE = 0x3000u;
constexpr uint32_t AIC_REG_SW_CLR_BASE = 0x4080u;
constexpr uint32_t AIC_REG_MASK_SET_BASE = 0x4100u;
constexpr uint32_t AIC_REG_IPI_MASK_SET_BASE = 0x5024u;
constexpr uint32_t AIC_REG_IPI_MASK_CLR_BASE = 0x5028u;
constexpr uint32_t AIC_CPU_STRIDE = 0x0080u;

constexpr uintptr_t PL310_BASE = 0x3e00'0000u;
constexpr uint32_t PL310_REG_TYPE = 0x0004u;
constexpr uint32_t PL310_REG_CTRL = 0x0100u;
constexpr uint32_t PL310_REG_CACHE_SYNC = 0x0730u;
constexpr uint32_t PL310_REG_CLEAN_INV_WAY = 0x07fcu;
constexpr uint32_t PL310_REG_FILTER_START = 0x0c00u;
constexpr uint32_t PL310_REG_FILTER_END = 0x0c04u;

constexpr uintptr_t PIO_REMAP_CTL = 0x3fb0'0000u;
constexpr uintptr_t CIF_BASE = 0x3fd0'0000u;
constexpr uint32_t CIF_REG_RTLIMIT = 0x0008u;
constexpr uint32_t CIF_REG_WTLIMIT = 0x000cu;
constexpr uint32_t CIF_REG_IDLETMR = 0x0010u;

typedef struct {
    uint32_t v_base_addr;
    uint32_t v_display;
    uint32_t v_row_bytes;
    uint32_t v_width;
    uint32_t v_height;
    uint32_t v_depth;
} xnu_boot_video_t;

typedef struct {
    uint16_t revision;
    uint16_t version;
    uint32_t virt_base;
    uint32_t phys_base;
    uint32_t mem_size;
    uint32_t top_of_kernel_data;
    xnu_boot_video_t video;
    uint32_t machine_type;
    uint32_t device_tree_p;
    uint32_t device_tree_len;
    char command_line[256];
} xnu_boot_args_t;

static_assert(sizeof(xnu_boot_args_t) == 0x138u, "xnu_boot_args_t size mismatch");

static void quiesce_miu_and_pl310()
{
    if (mmio_read32(PL310_BASE + PL310_REG_CTRL) & 1u) {
        // Drain and disable L1 D-cache before cleaning/disabling PL310 so dirty lines reach DRAM.
        mmu_dcache_disable_and_clean_all();

        uint32_t way_mask =
            (mmio_read32(PL310_BASE + PL310_REG_TYPE) & (1u << 18)) ? 0xffffu : 0x00ffu;

        mmio_write32(PL310_BASE + PL310_REG_CLEAN_INV_WAY, way_mask);
        for (uint32_t i = 0u;
             i < 1'000'000u && (mmio_read32(PL310_BASE + PL310_REG_CLEAN_INV_WAY) & way_mask);
             i++) {
        }

        mmio_write32(PL310_BASE + PL310_REG_CACHE_SYNC, 0u);
        for (uint32_t i = 0u;
             i < 1'000'000u && (mmio_read32(PL310_BASE + PL310_REG_CACHE_SYNC) & 1u);
             i++) {
        }

        mmio_write32(PL310_BASE + PL310_REG_CTRL, 0u);
        mmio_barrier();
    }

    mmio_write32(CIF_BASE + CIF_REG_RTLIMIT, 0x0000'0808u);
    mmio_write32(CIF_BASE + CIF_REG_WTLIMIT, 0x0000'0808u);
    mmio_write32(CIF_BASE + CIF_REG_IDLETMR, 0x0000'0010u);

    mmio_write32(PIO_REMAP_CTL, (mmio_read32(PIO_REMAP_CTL) & ~3u) | 2u);
    mmio_read32(PIO_REMAP_CTL);
    mmio_write32(PL310_BASE + PL310_REG_FILTER_END, 0x8000'0000u);
    mmio_write32(PL310_BASE + PL310_REG_FILTER_START, 0x0010'0001u);
    mmio_barrier();
}

static void quiesce_aic()
{
    uint32_t info = mmio_read32(AIC_BASE + AIC_REG_INFO);
    uint32_t n_hw_irqs = info & 0x3ffu;
    if (n_hw_irqs == 0u || n_hw_irqs > 512u)
        n_hw_irqs = 256u;
    uint32_t n_words = (n_hw_irqs + 31u) >> 5;
    uint32_t n_ext = ((info >> 16) & 0x1fu) + 1u;
    if (n_ext > 4u)
        n_ext = 2u;

    uint32_t glb_cfg = mmio_read32(AIC_BASE + AIC_REG_CFG);
    mmio_write32(AIC_BASE + AIC_REG_CFG, (glb_cfg & ~0x0000'0770u) | 0x0001'0771u);

    for (uint32_t w = 0u; w < n_words; w++) {
        mmio_write32(AIC_BASE + AIC_REG_MASK_SET_BASE + (uintptr_t)w * 4u, 0xffff'ffffu);
        mmio_write32(AIC_BASE + AIC_REG_SW_CLR_BASE + (uintptr_t)w * 4u, 0xffff'ffffu);
    }
    for (uint32_t i = 0u; i < n_hw_irqs; i++)
        mmio_write32(AIC_BASE + AIC_REG_TARGET_BASE + (uintptr_t)i * 4u, 1u);

    mmio_write32(AIC_BASE + AIC_REG_TMR_CTRL, 0x0000'000eu);
    mmio_write32(AIC_BASE + AIC_REG_TMR_STAT, 0x0000'0007u);
    mmio_write32(AIC_BASE + AIC_REG_TMR_ST_CLR, 0x0000'0003u);
    mmio_write32(AIC_BASE + AIC_REG_IPI_CLR, 0x8000'0001u);

    for (uint32_t c = 0u; c < n_ext; c++) {
        uintptr_t off = (uintptr_t)c * AIC_CPU_STRIDE;
        if (c == 0u) {
            mmio_write32(AIC_BASE + AIC_REG_IPI_MASK_SET_BASE + off, 0x0000'0001u);
            mmio_write32(AIC_BASE + AIC_REG_IPI_MASK_CLR_BASE + off, 0x8000'0000u);
        } else {
            mmio_write32(AIC_BASE + AIC_REG_IPI_MASK_SET_BASE + off, 0x8000'0001u);
        }
    }

    for (uint32_t i = 0u; i < 256u; i++) {
        uint32_t ack = mmio_read32(AIC_BASE + AIC_REG_IACK);
        uint32_t type = (ack >> 16) & 0x7u;
        if (type == 0u)
            break;
        if (type == 4u) {
            mmio_write32(AIC_BASE + AIC_REG_IPI_CLR, 0x8000'0001u);
        } else if (type == 1u) {
            uint32_t irq = ack & 0x3ffu;
            if (irq < n_hw_irqs)
                mmio_write32(AIC_BASE + AIC_REG_SW_CLR_BASE + (uintptr_t)(irq >> 5) * 4u,
                             1u << (irq & 31u));
        }
    }
}

static void quiesce_platform_for_xnu()
{
    mmio_write32(WDT_BASE + WDT_REG_CTRL, 0u);
    mmio_write32(WDT_BASE + WDT_REG_INTR, 0u);
    mmio_write32(WDT_BASE + WDT_REG_COUNT, 0u);

    mmio_write32(I2C0_BASE + I2C_REG_CTL, 0u);
    mmio_write32(I2C0_BASE + I2C_REG_STAT, I2C_STAT_INIT_CLEAR);
    pmgr_ps_reset(PMGR_PS_I2C0, 10u);

    pmgr_ps_reset(PMGR_PS_FMI0, 10u);
    pmgr_ps_reset(PMGR_PS_FMI0_BCH, 10u);
    pmgr_ps_reset(PMGR_PS_FMI1, 10u);
    pmgr_ps_reset(PMGR_PS_FMI1_BCH, 10u);
    pmgr_ps_reset(PMGR_PS_CDMA, 10u);

    usb_quiesce();
    quiesce_aic();
    quiesce_miu_and_pl310();
}

static bool boot_arg_has_token(const char *args, const char *tok)
{
    if (args == nullptr || tok == nullptr || tok[0] == '\0')
        return false;
    size_t tlen = strlen(tok);
    for (uint32_t i = 0u; args[i] != '\0';) {
        while (args[i] == ' ' || args[i] == '\t')
            i++;
        if (args[i] == '\0')
            break;
        uint32_t start = i;
        while (args[i] != '\0' && args[i] != ' ' && args[i] != '\t')
            i++;
        uint32_t wlen = i - start;
        if (wlen >= tlen && !memcmp(args + start, tok, tlen) &&
            (wlen == tlen || tok[tlen - 1u] == '=')) {
            return true;
        }
    }
    return false;
}

static void boot_error(const char *msg)
{
    io_set_color(0xffff'0000u, 0xff00'0000u);
    io_clear();
    printf("Boot error: %s\n\n", msg);
    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    puts("Press any button to return to menu...");
    io_btn_wait_click();
}

static void boot_quiesce_display()
{
    io_set_backlight(false, 0u);
    display_quiesce();
}

static bool boot_range_ok(uint32_t addr, uint32_t size)
{
    uint32_t self_start = (uint32_t)exec_self_start();
    uint32_t self_size = (uint32_t)(exec_self_end() - exec_self_start());
    return exec_in_dram(addr, size) &&
           !exec_ranges_overlap(addr, size, (uint32_t)VRAM_BASE, RESERVED_TOP_SIZE) &&
           !exec_ranges_overlap(addr, size, self_start, self_size);
}

static bool boot_read_open_file(fs_file_t *f, uint32_t dst_addr, uint32_t size, const char **err_msg)
{
    uint8_t *out = (uint8_t *)(uintptr_t)dst_addr;
    for (uint32_t rem = size; rem > 0u;) {
        uint32_t chunk = (rem > READ_CHUNK_SIZE) ? READ_CHUNK_SIZE : rem, got = 0u;
        if (!io_fs_read(f, out, chunk, &got) || got == 0u || got > chunk) {
            if (err_msg != nullptr)
                *err_msg = "disk read failed";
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

    fs_file_t kf;
    if (!io_fs_open(&kf, entry->kernel) || kf.size == 0ull || kf.size > MAX_IMAGE_SIZE) {
        io_fs_close(&kf);
        boot_error("kernel not found or invalid size");
        return false;
    }
    defer io_fs_close(&kf);

    uint32_t size = (uint32_t)kf.size;
    uint32_t load_addr = entry->load_addr;
    uint32_t entry_addr = entry->has_entry_addr ? entry->entry_addr : load_addr;

    if (!exec_in_dram(load_addr, size)) {
        boot_error("load_addr outside DRAM");
        return false;
    }
    if (!exec_in_dram(entry_addr & ~1u, (entry_addr & 1u) ? 2u : 4u)) {
        boot_error("entry_addr outside DRAM");
        return false;
    }
    if (((entry_addr & 1u) == 0u) && ((entry_addr & 3u) != 0u)) {
        boot_error("ARM entry_addr must be 4-byte aligned");
        return false;
    }
    if (exec_ranges_overlap(load_addr, size, (uint32_t)VRAM_BASE, RESERVED_TOP_SIZE)) {
        boot_error("load_addr overlaps VRAM/PRAM");
        return false;
    }

    uint32_t staging_addr = 0u, tramp_addr = 0u;
    if (!exec_pick_staging(size, load_addr, size, &staging_addr)) {
        boot_error("no safe staging buffer in DRAM");
        return false;
    }
    if (!exec_pick_trampoline(load_addr, size, staging_addr, size, &tramp_addr)) {
        boot_error("no safe trampoline page in DRAM");
        return false;
    }

    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    io_clear();
    printf("Loading %s (%u bytes) -> 0x%08x...\n", entry->kernel, size, load_addr);

    const char *err_msg = nullptr;
    if (!boot_read_open_file(&kf, staging_addr, size, &err_msg)) {
        boot_error((err_msg != nullptr) ? err_msg : "disk read failed");
        return false;
    }
    if (entry->quiesce_display)
        boot_quiesce_display();

    exec_params_t params = {
        .dst = load_addr,
        .src = staging_addr,
        .len = size,
        .entry = entry_addr,
        .flags = EXEC_FLAG_DISABLE_CACHES,
    };
    exec_jump_relocated(&params, tramp_addr);
}

static bool boot_alloc_dt(const macho_image_t *img,
                          uint32_t dt_raw_size,
                          uint32_t *out_phys,
                          uint32_t *out_alloc,
                          const char **err_msg)
{
    if (dt_raw_size == 0u || dt_raw_size > MAX_DT_SIZE) {
        *err_msg = "invalid DeviceTree size";
        return false;
    }
    uint32_t dt_phys = __builtin_align_up(img->max_paddr, 4096u);
    uint32_t dt_alloc_size = __builtin_align_up(dt_raw_size + 64u, 4096u);
    if (!boot_range_ok(dt_phys, dt_alloc_size)) {
        *err_msg = "DeviceTree overlaps reserved memory";
        return false;
    }
    *out_phys = dt_phys;
    *out_alloc = dt_alloc_size;
    return true;
}

static bool boot_xnu_finalize(const macho_image_t *img,
                              uint32_t dt_phys,
                              uint32_t dt_raw_size,
                              uint32_t dt_alloc_size,
                              const void *rd_src,
                              fs_file_t *rd_file,
                              const char *rd_path,
                              uint32_t rd_size,
                              const char *bootargs,
                              const char *splash,
                              const uint8_t *ticket_hash,
                              bool debug_enabled,
                              bool quiesce_display,
                              bool print_info,
                              const char **err_msg)
{
    uint32_t phys_base = DRAM_BASE;
    uint32_t pram_addr = DRAM_END - PRAM_SIZE;
    uint32_t vram_addr = (uint32_t)VRAM_BASE;
    uint32_t vram_size = pram_addr - vram_addr;
    uint32_t mem_size = vram_addr - phys_base;

    dt_tree_t dt;
    if (!dt_init(&dt, (void *)(uintptr_t)dt_phys, dt_raw_size, dt_alloc_size)) {
        *err_msg = "invalid DeviceTree binary";
        return false;
    }
    if (!dt_patch_s5l8940x(&dt, img, vram_addr, vram_size, pram_addr, PRAM_SIZE, 90u, 1u)) {
        *err_msg = "DeviceTree patch failed";
        return false;
    }
    dt_set_debug_enabled(&dt, debug_enabled);
    if (ticket_hash != nullptr)
        dt_set_root_ticket_hash(&dt, ticket_hash);
    if (!dt_add_memory_map(&dt, "DeviceTree", dt_phys, dt_alloc_size)) {
        *err_msg = "memory-map full (DeviceTree)";
        return false;
    }

    uint32_t cursor_phys = dt_phys + dt_alloc_size;

    char cmdline[256];
    strlcpy(cmdline, (bootargs != nullptr) ? bootargs : "", (uint32_t)sizeof(cmdline));

    if (rd_size > 0u) {
        uint32_t rd_phys = cursor_phys;
        uint32_t rd_alloc_size = __builtin_align_up(rd_size, 4096u);
        if (!boot_range_ok(rd_phys, rd_alloc_size)) {
            *err_msg = "ramdisk overlaps reserved memory";
            return false;
        }
        if (rd_src != nullptr) {
            memmove((void *)(uintptr_t)rd_phys, rd_src, rd_size);
            if (rd_alloc_size > rd_size)
                memset_explicit((uint8_t *)(uintptr_t)rd_phys + rd_size, 0, rd_alloc_size - rd_size);
        } else if (rd_file != nullptr) {
            if (print_info && rd_path != nullptr)
                printf("Loading ramdisk %s -> 0x%08x (%u B)...\n", rd_path, rd_phys, rd_size);
            if (rd_alloc_size > rd_size)
                memset_explicit((uint8_t *)(uintptr_t)rd_phys + rd_size, 0, rd_alloc_size - rd_size);
            if (!boot_read_open_file(rd_file, rd_phys, rd_size, err_msg)) {
                if (*err_msg == nullptr)
                    *err_msg = "failed to load ramdisk";
                return false;
            }
        } else {
            *err_msg = "invalid ramdisk source";
            return false;
        }
        if (!dt_add_memory_map(&dt, "RAMDisk", rd_phys, rd_alloc_size)) {
            *err_msg = "memory-map full (RAMDisk)";
            return false;
        }
        cursor_phys = rd_phys + rd_alloc_size;

        if (!boot_arg_has_token(cmdline, "rd=")) {
            if (cmdline[0] == '\0') {
                strlcpy(cmdline, "rd=md0", (uint32_t)sizeof(cmdline));
            } else {
                size_t len = strlen(cmdline);
                if (len > sizeof(cmdline) - 8u) {
                    *err_msg = "boot-args too long for rd=md0";
                    return false;
                }
                memmove(cmdline + 7u, cmdline, len + 1u);
                memcpy(cmdline, "rd=md0 ", 7u);
            }
        }
    }

    uint32_t bootargs_phys = __builtin_align_up(cursor_phys, 4096u);
    uint32_t bootargs_alloc = 0x1000u;
    uint32_t top_of_kernel_data = __builtin_align_up(bootargs_phys + bootargs_alloc, 16384u);
    uint32_t total_span = top_of_kernel_data - img->min_paddr;

    if (!boot_range_ok(bootargs_phys, top_of_kernel_data - bootargs_phys)) {
        *err_msg = "BootArgs/TTB area overlaps reserved memory";
        return false;
    }
    if (!dt_add_memory_map(&dt, "BootArgs", bootargs_phys, bootargs_alloc)) {
        *err_msg = "memory-map full (BootArgs)";
        return false;
    }

    memset_explicit((void *)(uintptr_t)bootargs_phys, 0, top_of_kernel_data - bootargs_phys);
    bool text_console = boot_arg_has_token(cmdline, "-v") || boot_arg_has_token(cmdline, "-s") ||
                        boot_arg_has_token(cmdline, "debug=");

    xnu_boot_args_t *ba = (xnu_boot_args_t *)(uintptr_t)bootargs_phys;
    ba->revision = XNU_BOOT_ARGS_REV;
    ba->version = XNU_BOOT_ARGS_VER;
    ba->virt_base = img->virt_base;
    ba->phys_base = phys_base;
    ba->mem_size = mem_size;
    ba->top_of_kernel_data = top_of_kernel_data;
    ba->video.v_base_addr = vram_addr;
    ba->video.v_display = text_console ? 0u : 1u;
    ba->video.v_row_bytes = DISPLAY_STRIDE;
    ba->video.v_width = DISPLAY_WIDTH;
    ba->video.v_height = DISPLAY_HEIGHT;
    ba->video.v_depth = 0x0000'0120u;
    ba->machine_type = 0u;
    ba->device_tree_p = img->virt_base + (dt_phys - phys_base);
    ba->device_tree_len = dt_alloc_size;
    strlcpy(ba->command_line, cmdline, (uint32_t)sizeof(ba->command_line));

    uint32_t tramp_addr = 0u;
    if (!exec_pick_trampoline(img->min_paddr, total_span, 0u, 0u, &tramp_addr)) {
        *err_msg = "no safe trampoline page in DRAM";
        return false;
    }

    pmgr_xnu_info_t pm = {};
    pmgr_prepare_for_xnu(&pm);

    if (print_info) {
        printf("BootArgs @ 0x%08x, topOfKernelData=0x%08x\n", bootargs_phys, top_of_kernel_data);
        printf("Args: [%s]\n", ba->command_line);
        printf("PMGR pre : cpu=0x%08x perf=0x%08x pll0=0x%08x b0=0x%02x b2=0x%02x\n",
               pm.pre_cpu_cfg,
               pm.pre_perf_ctl,
               pm.pre_pll0,
               (uint32_t)pm.pre_buck0,
               (uint32_t)pm.pre_buck2);
        printf("PMGR post: cpu=0x%08x perf=0x%08x pll0=0x%08x cpu1=0x%08x (~%u MHz)\n",
               pm.post_cpu_cfg,
               pm.post_perf_ctl,
               pm.post_pll0,
               pm.post_cpu1_ps,
               pm.cpu_mhz);
        puts("Booting XNU...");
    }

    if (quiesce_display)
        boot_quiesce_display();
    else if (splash != nullptr && splash[0] != '\0')
        display_draw_splash(splash, 0xffff'ffffu, 0xff00'0000u);

    quiesce_platform_for_xnu();

    exec_params_t params = {
        .dst = img->min_paddr,
        .src = img->min_paddr,
        .len = total_span,
        .entry = img->entry_phys,
        .arg0 = bootargs_phys,
        .flags = EXEC_FLAG_DISABLE_CACHES | EXEC_FLAG_PL310_OFF,
    };
    exec_jump_relocated(&params, tramp_addr);
}

bool boot_xnu_mem(const macho_image_t *img,
                  const void *dt_src,
                  uint32_t dt_raw_size,
                  const void *rd_src,
                  uint32_t rd_size,
                  const char *bootargs,
                  const uint8_t *ticket_hash,
                  bool debug_enabled,
                  bool quiesce_display,
                  const char **err_msg)
{
    if (img == nullptr || dt_src == nullptr || dt_raw_size == 0u || dt_raw_size > MAX_DT_SIZE) {
        *err_msg = "invalid DeviceTree buffer";
        return false;
    }

    uint32_t dt_phys = 0u, dt_alloc_size = 0u;
    if (!boot_alloc_dt(img, dt_raw_size, &dt_phys, &dt_alloc_size, err_msg))
        return false;
    if (rd_src != nullptr && rd_size > 0u &&
        exec_ranges_overlap(dt_phys, dt_alloc_size, (uint32_t)(uintptr_t)rd_src, rd_size)) {
        *err_msg = "DeviceTree destination overlaps ramdisk buffer";
        return false;
    }
    memmove((void *)(uintptr_t)dt_phys, dt_src, dt_raw_size);
    if (dt_alloc_size > dt_raw_size)
        memset_explicit((uint8_t *)(uintptr_t)dt_phys + dt_raw_size, 0, dt_alloc_size - dt_raw_size);

    return boot_xnu_finalize(img,
                             dt_phys,
                             dt_raw_size,
                             dt_alloc_size,
                             rd_src,
                             nullptr,
                             nullptr,
                             rd_size,
                             bootargs,
                             nullptr,
                             ticket_hash,
                             debug_enabled,
                             quiesce_display,
                             false,
                             err_msg);
}

static bool boot_xnu(const boot_entry_t *entry)
{
    const char *dt_path =
        (entry->devicetree[0] != '\0') ? entry->devicetree : "/boot/DeviceTree.bin";

    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    io_clear();
    printf("Loading kernel %s...\n", entry->kernel);

    macho_image_t img;
    const char *err_msg = nullptr;
    if (!macho_load(entry->kernel, DRAM_BASE, &img, &err_msg)) {
        boot_error((err_msg != nullptr) ? err_msg : "Mach-O load failed");
        return false;
    }
    printf("Loaded %u segments, entry=0x%08x\n", img.seg_count, img.entry_phys);

    fs_file_t dt_file;
    if (!io_fs_open(&dt_file, dt_path) || dt_file.size == 0ull || dt_file.size > MAX_DT_SIZE) {
        io_fs_close(&dt_file);
        boot_error("DeviceTree not found or invalid size");
        return false;
    }
    defer io_fs_close(&dt_file);

    uint32_t dt_raw_size = (uint32_t)dt_file.size, dt_phys = 0u, dt_alloc_size = 0u;
    if (!boot_alloc_dt(&img, dt_raw_size, &dt_phys, &dt_alloc_size, &err_msg)) {
        boot_error(err_msg);
        return false;
    }
    printf("Loading DeviceTree %s -> 0x%08x (%u B)...\n", dt_path, dt_phys, dt_raw_size);
    if (dt_alloc_size > dt_raw_size)
        memset_explicit((uint8_t *)(uintptr_t)dt_phys + dt_raw_size, 0, dt_alloc_size - dt_raw_size);
    if (!boot_read_open_file(&dt_file, dt_phys, dt_raw_size, &err_msg)) {
        boot_error((err_msg != nullptr) ? err_msg : "DeviceTree read failed");
        return false;
    }

    uint32_t rd_size = 0u;
    const char *rd_path = nullptr;
    fs_file_t rd_file = {};
    fs_file_t *rd_fp = nullptr;
    defer {
        if (rd_fp != nullptr)
            io_fs_close(rd_fp);
    }
    if (entry->ramdisk[0] != '\0') {
        if (!io_fs_open(&rd_file, entry->ramdisk) || rd_file.size == 0ull ||
            rd_file.size > MAX_IMAGE_SIZE) {
            io_fs_close(&rd_file);
            boot_error("ramdisk not found or invalid size");
            return false;
        }
        rd_fp = &rd_file;
        rd_size = (uint32_t)rd_file.size;
        rd_path = entry->ramdisk;
    }

    if (!boot_xnu_finalize(&img,
                           dt_phys,
                           dt_raw_size,
                           dt_alloc_size,
                           nullptr,
                           rd_fp,
                           rd_path,
                           rd_size,
                           entry->bootargs,
                           entry->splash,
                           nullptr,
                           entry->debug,
                           entry->quiesce_display,
                           true,
                           &err_msg)) {
        boot_error((err_msg != nullptr) ? err_msg : "XNU boot failed");
        return false;
    }
    return true;
}

bool boot_xnu_from_fs(const char *kernel_path, const char *dt_path, const char *bootargs)
{
    if (kernel_path == nullptr) {
        boot_error("null kernel path");
        return false;
    }
    boot_entry_t ent = {.type = BOOT_TYPE_XNU};
    strlcpy(ent.kernel, kernel_path, (uint32_t)sizeof(ent.kernel));
    if (dt_path != nullptr)
        strlcpy(ent.devicetree, dt_path, (uint32_t)sizeof(ent.devicetree));
    if (bootargs != nullptr)
        strlcpy(ent.bootargs, bootargs, (uint32_t)sizeof(ent.bootargs));
    return boot_xnu(&ent);
}

bool boot_execute(const boot_entry_t *entry)
{
    if (entry == nullptr) {
        boot_error("null boot entry");
        return false;
    }
    if (entry->type == BOOT_TYPE_DFU) {
        return dfu_boot();
    } else if (entry->type == BOOT_TYPE_RECOVERY) {
        return recovery_boot();
    } else if (entry->type == BOOT_TYPE_REBOOT) {
        io_reboot();
    } else if (entry->type == BOOT_TYPE_RAW) {
        return boot_raw(entry);
    } else if (entry->type == BOOT_TYPE_XNU) {
        return boot_xnu(entry);
    } else {
        boot_error("unknown boot entry type");
        return false;
    }
}
