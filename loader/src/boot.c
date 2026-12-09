#include <boot.h>
#include <devicetree.h>
#include <display.h>
#include <exec.h>
#include <hw_regs.h>
#include <io.h>
#include <macho.h>
#include <mmio.h>
#include <pmgr.h>

#include <stddefer.h>

constexpr uint32_t MAX_IMAGE_SIZE = 64u * 1024u * 1024u;
constexpr uint32_t MAX_DT_SIZE = 2u * 1024u * 1024u;
constexpr uint32_t READ_CHUNK_SIZE = 256u * 1024u;
constexpr uint32_t DRAM_BASE = 0x8000'0000u;
constexpr uint32_t DRAM_END = 0xa000'0000u;
constexpr uint32_t PRAM_SIZE = 0x4000u;
constexpr uint32_t VRAM_SIZE = DISPLAY_STRIDE * DISPLAY_HEIGHT;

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

static inline uint32_t align_up(uint32_t val, uint32_t align)
{
    return (val + align - 1u) & ~(align - 1u);
}

static void boot_memzero(void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    for (uint32_t i = 0u; i < len; i++) {
        p[i] = 0u;
    }
}

static void quiesce_miu_and_pl310(void)
{
    if ((mmio_read32(PL310_BASE + PL310_REG_CTRL) & 1u) != 0u) {
        uint32_t aux = mmio_read32(PL310_BASE + PL310_REG_TYPE);
        uint32_t way_mask = ((aux & (1u << 18)) != 0u) ? 0xffffu : 0x00ffu;

        mmio_write32(PL310_BASE + PL310_REG_CLEAN_INV_WAY, way_mask);
        for (uint32_t i = 0u; i < 1'000'000u; i++) {
            if ((mmio_read32(PL310_BASE + PL310_REG_CLEAN_INV_WAY) & way_mask) == 0u) {
                break;
            }
        }

        mmio_write32(PL310_BASE + PL310_REG_CACHE_SYNC, 0u);
        for (uint32_t i = 0u; i < 1'000'000u; i++) {
            if ((mmio_read32(PL310_BASE + PL310_REG_CACHE_SYNC) & 1u) == 0u) {
                break;
            }
        }

        mmio_write32(PL310_BASE + PL310_REG_CTRL, 0u);
        mmio_barrier();
    }

    mmio_write32(CIF_BASE + CIF_REG_RTLIMIT, 0x0000'0808u);
    mmio_write32(CIF_BASE + CIF_REG_WTLIMIT, 0x0000'0808u);
    mmio_write32(CIF_BASE + CIF_REG_IDLETMR, 0x0000'0010u);

    mmio_write32(PIO_REMAP_CTL, (mmio_read32(PIO_REMAP_CTL) & ~3u) | 2u);
    (void)mmio_read32(PIO_REMAP_CTL);
    mmio_write32(PL310_BASE + PL310_REG_FILTER_END, 0x8000'0000u);
    mmio_write32(PL310_BASE + PL310_REG_FILTER_START, 0x0010'0001u);
    mmio_barrier();
}

static void quiesce_aic(void)
{
    uint32_t info = mmio_read32(AIC_BASE + AIC_REG_INFO);
    uint32_t n_hw_irqs = info & 0x3ffu;
    if (n_hw_irqs == 0u || n_hw_irqs > 512u) {
        n_hw_irqs = 256u;
    }
    uint32_t n_words = (n_hw_irqs + 31u) >> 5;
    uint32_t n_ext = ((info >> 16) & 0x1fu) + 1u;
    if (n_ext > 4u) {
        n_ext = 2u;
    }

    uint32_t glb_cfg = mmio_read32(AIC_BASE + AIC_REG_CFG);
    glb_cfg = (glb_cfg & ~0x0000'0770u) | 0x0001'0771u; // ACG | IWT(7) | EWT(7) | IEN
    mmio_write32(AIC_BASE + AIC_REG_CFG, glb_cfg);

    for (uint32_t w = 0u; w < n_words; w++) {
        mmio_write32(AIC_BASE + AIC_REG_MASK_SET_BASE + (uintptr_t)w * 4u, 0xffff'ffffu);
        mmio_write32(AIC_BASE + AIC_REG_SW_CLR_BASE + (uintptr_t)w * 4u, 0xffff'ffffu);
    }

    for (uint32_t i = 0u; i < n_hw_irqs; i++) {
        mmio_write32(AIC_BASE + AIC_REG_TARGET_BASE + (uintptr_t)i * 4u, 1u);
    }

    mmio_write32(AIC_BASE + AIC_REG_TMR_CTRL, 0x0000'000eu); // IMD | EMD | SMD, EN=0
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
        if (type == 0u) {
            break;
        }
        if (type == 4u) {
            mmio_write32(AIC_BASE + AIC_REG_IPI_CLR, 0x8000'0001u);
        } else if (type == 1u) {
            uint32_t irq = ack & 0x3ffu;
            if (irq < n_hw_irqs) {
                mmio_write32(AIC_BASE + AIC_REG_SW_CLR_BASE + (uintptr_t)(irq >> 5) * 4u,
                             1u << (irq & 31u));
            }
        }
    }
}

static void quiesce_platform_for_xnu(void)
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

    quiesce_aic();
    quiesce_miu_and_pl310();
}

static bool boot_arg_has_token(const char *args, const char *tok)
{
    if (args == nullptr || tok == nullptr) {
        return false;
    }
    uint32_t tlen = config_str_len(tok);
    uint32_t i = 0u;
    while (args[i] != '\0') {
        while (args[i] == ' ' || args[i] == '\t') {
            i++;
        }
        if (args[i] == '\0') {
            break;
        }
        uint32_t start = i;
        while (args[i] != '\0' && args[i] != ' ' && args[i] != '\t') {
            i++;
        }
        uint32_t wlen = i - start;
        if (wlen >= tlen) {
            bool eq = true;
            for (uint32_t k = 0u; k < tlen; k++) {
                if (args[start + k] != tok[k]) {
                    eq = false;
                    break;
                }
            }
            if (eq && (wlen == tlen || tok[tlen - 1u] == '=')) {
                return true;
            }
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
    (void)io_btn_wait_click();
}

static bool boot_load_file(const char *path, uint32_t dst_addr, uint32_t size)
{
    fs_file_t f;
    if (!io_fs_open(&f, path)) {
        boot_error("failed to open file");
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

static bool boot_xnu(const boot_entry_t *entry)
{
    const char *dt_path =
        (entry->devicetree[0] != '\0') ? entry->devicetree : "/boot/DeviceTree.bin";

    uint32_t phys_base = DRAM_BASE;
    uint32_t pram_addr = DRAM_END - PRAM_SIZE;
    uint32_t vram_addr = (uint32_t)VRAM_BASE;
    uint32_t vram_size = pram_addr - vram_addr;
    uint32_t mem_size = vram_addr - phys_base;

    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    io_clear();
    printf("Loading kernel %s...\n", entry->kernel);

    macho_image_t img;
    const char *err_msg = nullptr;
    if (!macho_load(entry->kernel, phys_base, &img, &err_msg)) {
        boot_error((err_msg != nullptr) ? err_msg : "Mach-O load failed");
        return false;
    }
    printf("Loaded %u segments, entry=0x%08x\n", img.seg_count, img.entry_phys);

    uint64_t dt_size64 = 0ull;
    if (!io_fs_file_size(dt_path, &dt_size64) || dt_size64 == 0ull || dt_size64 > MAX_DT_SIZE) {
        boot_error("DeviceTree not found or invalid size");
        return false;
    }
    uint32_t dt_raw_size = (uint32_t)dt_size64;
    uint32_t dt_phys = align_up(img.max_paddr, 4096u);
    uint32_t dt_alloc_size = align_up(dt_raw_size + 64u, 4096u);

    uint32_t self_start = (uint32_t)exec_self_start();
    uint32_t self_size = (uint32_t)(exec_self_end() - exec_self_start());

    if (!exec_in_dram(dt_phys, dt_alloc_size) ||
        exec_ranges_overlap(dt_phys, dt_alloc_size, vram_addr, VRAM_SIZE) ||
        exec_ranges_overlap(dt_phys, dt_alloc_size, self_start, self_size)) {
        boot_error("DeviceTree overlaps reserved memory");
        return false;
    }

    printf("Loading DeviceTree %s -> 0x%08x (%u B)...\n", dt_path, dt_phys, dt_raw_size);
    boot_memzero((void *)(uintptr_t)dt_phys, dt_alloc_size);
    if (!boot_load_file(dt_path, dt_phys, dt_raw_size)) {
        return false;
    }

    dt_tree_t dt;
    if (!dt_init(&dt, (void *)(uintptr_t)dt_phys, dt_raw_size, dt_alloc_size)) {
        boot_error("invalid DeviceTree binary");
        return false;
    }

    if (!dt_patch_s5l8940x(&dt, &img, vram_addr, vram_size, pram_addr, PRAM_SIZE, 90u, 1u)) {
        boot_error("DeviceTree patch failed");
        return false;
    }
    dt_set_debug_enabled(&dt, entry->debug);
    if (!dt_add_memory_map(&dt, "DeviceTree", dt_phys, dt_alloc_size)) {
        boot_error("memory-map full (DeviceTree)");
        return false;
    }

    uint32_t cursor_phys = dt_phys + dt_alloc_size;

    char cmdline[256];
    config_str_copy(cmdline, (uint32_t)sizeof(cmdline), entry->bootargs);

    if (entry->ramdisk[0] != '\0') {
        uint64_t rd_size64 = 0ull;
        if (!io_fs_file_size(entry->ramdisk, &rd_size64) || rd_size64 == 0ull ||
            rd_size64 > MAX_IMAGE_SIZE) {
            boot_error("ramdisk not found or invalid size");
            return false;
        }
        uint32_t rd_size = (uint32_t)rd_size64;
        uint32_t rd_phys = cursor_phys;
        uint32_t rd_alloc_size = align_up(rd_size, 4096u);

        if (!exec_in_dram(rd_phys, rd_alloc_size) ||
            exec_ranges_overlap(rd_phys, rd_alloc_size, vram_addr, VRAM_SIZE) ||
            exec_ranges_overlap(rd_phys, rd_alloc_size, self_start, self_size)) {
            boot_error("ramdisk overlaps reserved memory");
            return false;
        }

        printf("Loading ramdisk %s -> 0x%08x (%u B)...\n", entry->ramdisk, rd_phys, rd_size);
        boot_memzero((void *)(uintptr_t)rd_phys, rd_alloc_size);
        if (!boot_load_file(entry->ramdisk, rd_phys, rd_size)) {
            return false;
        }
        if (!dt_add_memory_map(&dt, "RAMDisk", rd_phys, rd_alloc_size)) {
            boot_error("memory-map full (RAMDisk)");
            return false;
        }
        cursor_phys = rd_phys + rd_alloc_size;

        if (!boot_arg_has_token(cmdline, "rd=")) {
            char tmp[256];
            config_str_copy(tmp, (uint32_t)sizeof(tmp), "rd=md0");
            if (cmdline[0] != '\0') {
                uint32_t p = config_str_len(tmp);
                if (p + 1u < (uint32_t)sizeof(tmp)) {
                    tmp[p++] = ' ';
                    tmp[p] = '\0';
                    config_str_copy(tmp + p, (uint32_t)sizeof(tmp) - p, cmdline);
                }
            }
            config_str_copy(cmdline, (uint32_t)sizeof(cmdline), tmp);
        }
    }

    uint32_t bootargs_phys = align_up(cursor_phys, 4096u);
    uint32_t bootargs_alloc = 0x1000u;
    uint32_t top_of_kernel_data = align_up(bootargs_phys + bootargs_alloc, 16384u);
    uint32_t total_span = top_of_kernel_data - img.min_paddr;

    if (!exec_in_dram(bootargs_phys, top_of_kernel_data - bootargs_phys) ||
        exec_ranges_overlap(
            bootargs_phys, top_of_kernel_data - bootargs_phys, vram_addr, VRAM_SIZE) ||
        exec_ranges_overlap(
            bootargs_phys, top_of_kernel_data - bootargs_phys, self_start, self_size)) {
        boot_error("BootArgs/TTB area overlaps reserved memory");
        return false;
    }

    if (!dt_add_memory_map(&dt, "BootArgs", bootargs_phys, bootargs_alloc)) {
        boot_error("memory-map full (BootArgs)");
        return false;
    }

    boot_memzero((void *)(uintptr_t)bootargs_phys, top_of_kernel_data - bootargs_phys);

    bool text_console = boot_arg_has_token(cmdline, "-v") || boot_arg_has_token(cmdline, "-s") ||
                        boot_arg_has_token(cmdline, "debug=");

    xnu_boot_args_t *ba = (xnu_boot_args_t *)(uintptr_t)bootargs_phys;
    ba->revision = XNU_BOOT_ARGS_REV;
    ba->version = XNU_BOOT_ARGS_VER;
    ba->virt_base = img.virt_base;
    ba->phys_base = phys_base;
    ba->mem_size = mem_size;
    ba->top_of_kernel_data = top_of_kernel_data;
    ba->video.v_base_addr = vram_addr;
    ba->video.v_display = text_console ? 0u : 1u;
    ba->video.v_row_bytes = DISPLAY_STRIDE;
    ba->video.v_width = DISPLAY_WIDTH;
    ba->video.v_height = DISPLAY_HEIGHT;
    ba->video.v_depth = 0x0000'0120u; // 32bpp, rotate=1 (90 deg), scale=1 (1-1=0)
    ba->machine_type = 0u;
    ba->device_tree_p = img.virt_base + (dt_phys - phys_base);
    ba->device_tree_len = dt_alloc_size;
    config_str_copy(ba->command_line, (uint32_t)sizeof(ba->command_line), cmdline);

    uint32_t tramp_addr = 0u;
    if (!exec_pick_trampoline(img.min_paddr, total_span, 0u, 0u, &tramp_addr)) {
        boot_error("no safe trampoline page in DRAM");
        return false;
    }

    pmgr_xnu_info_t pm = {};
    pmgr_prepare_for_xnu(&pm);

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

    {
        char sn[20] = {};
        uint8_t wmac[6] = {};
        uint8_t bmac[6] = {};
        fs_syscfg_diag_t sd = {};
        fs_syscfg_get_diag(&sd);
        (void)fs_syscfg_copy('SrNm', sn, 16u);
        (void)fs_syscfg_copy('WMac', wmac, 6u);
        (void)fs_syscfg_copy('BMac', bmac, 6u);
        printf("SysCfg: keys=%u SN=%s W=%02x:%02x:%02x:%02x:%02x:%02x "
               "B=%02x:%02x:%02x:%02x:%02x:%02x\n",
               fs_syscfg_key_count(),
               sn[0] ? sn : "<none>",
               (uint32_t)wmac[0],
               (uint32_t)wmac[1],
               (uint32_t)wmac[2],
               (uint32_t)wmac[3],
               (uint32_t)wmac[4],
               (uint32_t)wmac[5],
               (uint32_t)bmac[0],
               (uint32_t)bmac[1],
               (uint32_t)bmac[2],
               (uint32_t)bmac[3],
               (uint32_t)bmac[4],
               (uint32_t)bmac[5]);
        if (fs_syscfg_key_count() == 0u) {
            printf("SysCfg diag: blks=%u pg=%u sp=%u ok=%u bl=%u er=%u bbt=0x%x "
                   "sp=(0x%x,0x%x) u=0x%x sz=%u mag=0x%08x sblk=0x%x w0=0x%08x\n",
                   sd.blocks_per_ce,
                   sd.pages_per_blk,
                   sd.ce_split,
                   sd.cnt_ok,
                   sd.cnt_blank,
                   sd.cnt_err,
                   sd.bbt_blk,
                   sd.bbt_sp2,
                   sd.bbt_sp3,
                   sd.uniq_blk,
                   sd.uniq_flash_sz,
                   sd.uniq_magic,
                   sd.sample_blk,
                   sd.sample_w0);
        }
    }

    puts("Booting XNU...");

    if (entry->quiesce_display) {
        io_set_backlight(false, 0u);
        display_quiesce();
    }

    quiesce_platform_for_xnu();

    exec_params_t params = {
        .dst = img.min_paddr,
        .src = img.min_paddr,
        .len = total_span,
        .entry = img.entry_phys,
        .arg0 = bootargs_phys,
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
    if (entry->type == BOOT_TYPE_XNU) {
        return boot_xnu(entry);
    }

    boot_error("unknown boot entry type");
    return false;
}
