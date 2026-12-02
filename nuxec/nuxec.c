#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <libgen.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <notify.h>
#include <signal.h>
#include <stddefer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nuxec.h"

constexpr auto MiB = 1024u * 1024u;
constexpr auto KERNEL_MIN_END = 64u * MiB;
constexpr auto LOADER_WINDOW = 8u * MiB;
constexpr auto ALIGN_1MIB_MASK = ~(MiB - 1u);

static bool g_verbose = false;

#define VLOG(...)                                                                                  \
    do {                                                                                           \
        if (g_verbose) {                                                                           \
            printf(__VA_ARGS__);                                                                   \
            fflush(stdout);                                                                        \
        }                                                                                          \
    } while (0)

static int usage(char *argv0, int code)
{
    const char *name = (argv0 && *argv0) ? basename(argv0) : "nuxec";
    fprintf(stderr, "usage: %s [-vh] [-n] [-a addr] [-w sec] (-p | -s | -e filename)\n", name);
    return code;
}

static bool parse_u32(const char *s, uint32_t *out)
{
    if (!s || !*s)
        return false;
    errno = 0;
    char *end = nullptr;
    unsigned long long val = strtoull(s, &end, 0);
    if (errno != 0 || *end != '\0' || val > 0xFFFFFFFFull)
        return false;
    *out = (uint32_t)val;
    return true;
}

static bool parse_wake_sec(const char *s, double *out)
{
    if (!s || !*s)
        return false;
    errno = 0;
    char *end = nullptr;
    double val = strtod(s, &end);
    if (errno != 0 || *end != '\0' || !(val >= 0.1 && val <= 300.0))
        return false;
    *out = val;
    return true;
}

static hw_layout_t probe(mach_port_t master)
{
    hw_layout_t layout = {};

    dt_region_t text =
        dt_read_region(master, "IODeviceTree:/chosen/memory-map", CFSTR("Kernel-__TEXT"));
    dt_region_t vram = dt_read_region(master, "IODeviceTree:/vram", CFSTR("reg"));
    dt_region_t pram = dt_read_region(master, "IODeviceTree:/pram", CFSTR("reg"));

    if (!text.addr || !vram.addr || !vram.size)
        return layout;

    uint32_t phys_base = text.addr & ALIGN_1MIB_MASK;
    uint32_t mem_end = (pram.addr && pram.size) ? (pram.addr + pram.size) : (vram.addr + vram.size);

    layout.phys_base = phys_base;
    layout.mem_size = (mem_end > phys_base) ? (mem_end - phys_base) : 0;
    layout.vram_addr = vram.addr;
    layout.vram_size = vram.size;
    layout.load_addr = (vram.addr > phys_base + KERNEL_MIN_END)
                           ? ((vram.addr - LOADER_WINDOW) & ALIGN_1MIB_MASK)
                           : 0;
    return layout;
}

static void dump_layout(const hw_layout_t *l)
{
    printf("hw_layout_t:\n"
           "    phys_base = 0x%08x\n"
           "    mem_size  = 0x%08x\n"
           "    vram_addr = 0x%08x\n"
           "    vram_size = 0x%08x\n"
           "    load_addr = 0x%08x\n",
           l->phys_base,
           l->mem_size,
           l->vram_addr,
           l->vram_size,
           l->load_addr);
}

static int payload_read(const char *path,
                        const hw_layout_t *hw,
                        uint8_t **out_buf,
                        size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return -1;
    }
    defer { fclose(f); }

    if (fseek(f, 0, SEEK_END) != 0) {
        perror("fseek");
        return -1;
    }

    long len = ftell(f);
    if (len <= 0) {
        fprintf(stderr, "invalid payload size: %ld\n", len);
        return -1;
    }
    rewind(f);

    size_t sz = (size_t)len;
    size_t aligned = (sz + 3u) & ~3u;
    if (aligned < sz || (uint64_t)hw->load_addr + aligned > hw->vram_addr) {
        fprintf(stderr,
                "payload too large (0x%zx bytes at 0x%08x overlaps VRAM at 0x%08x)\n",
                aligned,
                hw->load_addr,
                hw->vram_addr);
        return -1;
    }

    uint8_t *buf = calloc(1, aligned);
    if (!buf) {
        perror("calloc");
        return -1;
    }

    bool ok = false;
    defer
    {
        if (!ok)
            free(buf);
    };

    if (fread(buf, 1, sz, f) != sz) {
        fprintf(stderr, "fread failed\n");
        return -1;
    }

    *out_buf = buf;
    *out_size = aligned;
    ok = true;
    return 0;
}

static int vm_attach(nuxec_ctx_t *ctx)
{
    kern_return_t kr = task_for_pid(mach_task_self(), 0, &ctx->ktask);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr,
                "task_for_pid(0) failed: %s (check ldid entitlements)\n",
                mach_error_string(kr));
        return -1;
    }
    return 0;
}

static bool is_arm_kernel_hdr(task_t ktask, vm_address_t addr)
{
    pointer_t buf = 0;
    mach_msg_type_number_t sz = 0;
    if (vm_read(ktask, addr, 512, &buf, &sz) != KERN_SUCCESS)
        return false;

    defer
    {
        if (buf)
            vm_deallocate(mach_task_self(), buf, sz);
    };

    if (sz < sizeof(struct mach_header))
        return false;

    const auto *hdr = (const struct mach_header *)buf;
    return (hdr->magic == MH_MAGIC && hdr->cputype == CPU_TYPE_ARM && hdr->filetype == MH_EXECUTE);
}

static int vm_find_kernel(nuxec_ctx_t *ctx)
{
    vm_address_t addr = ctx->hw.phys_base + 0x01200000u;
    natural_t depth = 0;

    while (true) {
        vm_size_t size = 0;
        vm_region_submap_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;

        if (vm_region_recurse_64(
                ctx->ktask, &addr, &size, &depth, (vm_region_info_t)&info, &count) !=
            KERN_SUCCESS) {
            break;
        }

        if (size > 1024u * 1024u * 1024u) {
            VLOG("[vm] >1GiB region: addr=0x%08x size=0x%08x submap=%u\n",
                 (uint32_t)addr,
                 (uint32_t)size,
                 info.is_submap);

            if (is_arm_kernel_hdr(ctx->ktask, addr + 0x201000u)) {
                ctx->kbase = addr + 0x200000u;
                return 0;
            }
            if (is_arm_kernel_hdr(ctx->ktask, addr + 0x1000u)) {
                ctx->kbase = addr;
                return 0;
            }
            break;
        }

        if (!size || addr + size <= addr)
            break;
        addr += size;
    }

    fprintf(stderr, "failed to locate kernel base\n");
    return -1;
}

static const uint8_t *find_pattern(const uint8_t *hay,
                                   size_t hay_len,
                                   const uint8_t *needle,
                                   size_t needle_len)
{
    if (hay_len < needle_len)
        return nullptr;
    for (size_t i = 0; i <= hay_len - needle_len; i++) {
        if (hay[i] == needle[0] && memcmp(hay + i, needle, needle_len) == 0)
            return hay + i;
    }
    return nullptr;
}

static int vm_find_wake_vector(nuxec_ctx_t *ctx)
{
    constexpr size_t SCAN_SZ = 2u * MiB;
    constexpr size_t CHUNK_SZ = 2048u;

    uint8_t *buf = malloc(SCAN_SZ);
    if (!buf) {
        perror("malloc");
        return -1;
    }
    defer { free(buf); };

    size_t read_total = 0;
    for (size_t off = 0; off < SCAN_SZ; off += CHUNK_SZ) {
        pointer_t rbuf = 0;
        mach_msg_type_number_t rsz = 0;
        kern_return_t kr = vm_read(ctx->ktask, ctx->kbase + 0x1000u + off, CHUNK_SZ, &rbuf, &rsz);
        if (kr != KERN_SUCCESS || !rbuf)
            break;

        defer { vm_deallocate(mach_task_self(), rbuf, rsz); };

        if (rsz < CHUNK_SZ)
            break;

        memcpy(buf + off, (const void *)rbuf, CHUNK_SZ);
        read_total += CHUNK_SZ;
    }

    static const uint8_t sig[] = {
        0x0E,
        0xE0,
        0x9F,
        0xE7, // ldr lr, [pc, lr]
        0xFF,
        0xFF,
        0xFF,
        0xEA, // b .+4
        0xC0,
        0x00,
        0x0C,
        0xF1, // cpsid if
    };

    const uint8_t *match = find_pattern(buf, read_total, sig, sizeof(sig));
    if (!match) {
        fprintf(stderr, "wake signature not found (scanned 0x%zx bytes)\n", read_total);
        return -1;
    }

    size_t offset = (size_t)(match - buf);
    if (find_pattern(match + 1, read_total - offset - 1, sig, sizeof(sig))) {
        fprintf(stderr, "wake signature is not unique\n");
        return -1;
    }

    ctx->wake_hook = ctx->kbase + 0x1000u + offset;
    return 0;
}

static int vm_stage_payload(const nuxec_ctx_t *ctx, const uint8_t *buf, size_t len)
{
    vm_address_t dst = ctx->kbase + (ctx->hw.load_addr - ctx->hw.phys_base);
    constexpr size_t CHUNK_SZ = 2048u;
    for (size_t off = 0; off < len; off += CHUNK_SZ) {
        size_t part = (len - off < CHUNK_SZ) ? (len - off) : CHUNK_SZ;
        auto kr =
            vm_write(ctx->ktask, dst + off, (vm_offset_t)(buf + off), (mach_msg_type_number_t)part);
        if (kr != KERN_SUCCESS) {
            fprintf(stderr,
                    "vm_write failed at 0x%08x: %s\n",
                    (uint32_t)(dst + off),
                    mach_error_string(kr));
            return -1;
        }
    }
    return 0;
}

static int vm_arm_wakeup(const nuxec_ctx_t *ctx)
{
    vm_size_t page_mask = vm_page_size - 1;
    if ((ctx->wake_hook & page_mask) > vm_page_size - 8) {
        fprintf(stderr, "wake_hook crosses page boundary: 0x%08x\n", (uint32_t)ctx->wake_hook);
        return -1;
    }

    uint32_t opc[2] = {0xE51FF004u, (uint32_t)ctx->hw.load_addr};
    kern_return_t kr = vm_write(ctx->ktask, ctx->wake_hook, (vm_offset_t)opc, sizeof(opc));

    if (kr == KERN_PROTECTION_FAILURE) {
        vm_address_t page = ctx->wake_hook & ~page_mask;
        kr = vm_protect(
            ctx->ktask, page, vm_page_size, FALSE, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE);
        if (kr != KERN_SUCCESS) {
            fprintf(stderr, "vm_protect failed: %s\n", mach_error_string(kr));
            return -1;
        }
        kr = vm_write(ctx->ktask, ctx->wake_hook, (vm_offset_t)opc, sizeof(opc));
    }

    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "vm_write(wake_hook) failed: %s\n", mach_error_string(kr));
        return -1;
    }
    return 0;
}

static int pm_sleep(mach_port_t master, double wake_sec)
{
    signal(SIGHUP, SIG_IGN);
    signal(SIGINT, SIG_IGN);

    io_connect_t pm = IOPMFindPowerManagement(master);
    if (!pm) {
        fprintf(stderr, "IOPMFindPowerManagement failed\n");
        return -1;
    }
    defer { IOServiceClose(pm); };

    __block bool event_fired = false;
    int token = 0;
    uint32_t st = notify_register_dispatch(
        "com.apple.powermanagement.systempowerstate", &token, dispatch_get_main_queue(), ^(int) {
          VLOG("[pm] systempowerstate fired, scheduling wake in %.1fs\n", wake_sec);

          CFDateRef wake_at =
              CFDateCreate(kCFAllocatorDefault, CFAbsoluteTimeGetCurrent() + wake_sec);
          defer { CFRelease(wake_at); };

          IOReturn err = IOPMSchedulePowerEvent(wake_at, nullptr, CFSTR("WakeRelativeToSleep"));
          VLOG("[pm] IOPMSchedulePowerEvent -> 0x%x\n", err);
          if (err != KERN_SUCCESS)
              fprintf(stderr, "IOPMSchedulePowerEvent failed: 0x%x\n", err);

          event_fired = (err == KERN_SUCCESS);
          CFRunLoopStop(CFRunLoopGetMain());
        });

    if (st != NOTIFY_STATUS_OK) {
        fprintf(stderr, "notify_register_dispatch failed: %u\n", st);
        return -1;
    }
    defer { notify_cancel(token); };

    dispatch_source_t timer =
        dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    defer
    {
        dispatch_source_cancel(timer);
        dispatch_release(timer);
    };

    dispatch_source_set_timer(
        timer, dispatch_time(DISPATCH_TIME_NOW, 10ull * NSEC_PER_SEC), DISPATCH_TIME_FOREVER, 0);
    dispatch_source_set_event_handler(timer, ^{
      fprintf(stderr, "timeout waiting for systempowerstate\n");
      CFRunLoopStop(CFRunLoopGetMain());
    });
    dispatch_resume(timer);

    sync();
    mach_timespec_t wait_ts = {.tv_sec = 2, .tv_nsec = 0};
    IOKitWaitQuiet(master, &wait_ts);

    IOReturn err = 0;
    for (int i = 0; i < 10; i++) {
        err = IOPMSleepSystem(pm);
        VLOG("[pm] IOPMSleepSystem try %d -> 0x%x\n", i, err);
        if (err == KERN_SUCCESS)
            break;
        sleep(1);
    }

    if (err != KERN_SUCCESS) {
        fprintf(stderr, "IOPMSleepSystem failed: 0x%x\n", err);
    } else {
        VLOG("[pm] entering CFRunLoopRun\n");
        CFRunLoopRun();
        VLOG("[pm] CFRunLoopRun exited (event_fired=%d)\n", event_fired);
    }

    return (err == KERN_SUCCESS && event_fired) ? 0 : -1;
}

int main(int argc, char *argv[argc + 1])
{
    int mode = 0;
    const char *filename = nullptr;
    bool dry_run = false;
    bool has_addr = false;
    uint32_t custom_addr = 0;
    double wake_sec = 2.0;

    opterr = 0;
    for (int opt; (opt = getopt(argc, argv, "pse:a:w:nvh")) != -1;) {
        switch (opt) {
        case 'p':
        case 's':
        case 'e':
            if (mode)
                return usage(argv[0], EXIT_FAILURE);
            mode = opt;
            if (opt == 'e')
                filename = optarg;
            break;
        case 'a':
            if (!parse_u32(optarg, &custom_addr) || (custom_addr & 3u) != 0) {
                fprintf(stderr, "invalid 4-byte aligned address: %s\n", optarg);
                return EXIT_FAILURE;
            }
            has_addr = true;
            break;
        case 'w':
            if (!parse_wake_sec(optarg, &wake_sec)) {
                fprintf(stderr, "invalid wake delay (0.1..300.0): %s\n", optarg);
                return EXIT_FAILURE;
            }
            break;
        case 'n':
            dry_run = true;
            break;
        case 'v':
            g_verbose = true;
            break;
        case 'h':
            return usage(argv[0], EXIT_SUCCESS);
        default:
            return usage(argv[0], EXIT_FAILURE);
        }
    }

    if (!mode || optind != argc || (dry_run && mode != 'e') || (has_addr && mode == 's'))
        return usage(argv[0], EXIT_FAILURE);

    mach_port_t master = 0;
    kern_return_t kr = IOMasterPort(0, &master);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "IOMasterPort failed: %s\n", mach_error_string(kr));
        return EXIT_FAILURE;
    }

    if (mode == 's')
        return (pm_sleep(master, wake_sec) == 0) ? EXIT_SUCCESS : EXIT_FAILURE;

    nuxec_ctx_t ctx = {.hw = probe(master)};
    if (!ctx.hw.load_addr) {
        fprintf(stderr, "hw_probe failed\n");
        return EXIT_FAILURE;
    }

    if (has_addr) {
        if (custom_addr < ctx.hw.phys_base + 0x01000000u || custom_addr >= ctx.hw.vram_addr) {
            fprintf(stderr,
                    "address 0x%08x outside safe RAM [0x%08x..0x%08x)\n",
                    custom_addr,
                    ctx.hw.phys_base + 0x01000000u,
                    ctx.hw.vram_addr);
            return EXIT_FAILURE;
        }
        ctx.hw.load_addr = custom_addr;
    }

    uint8_t *payload = nullptr;
    size_t payload_sz = 0;
    defer { free(payload); };

    if (mode == 'e' && payload_read(filename, &ctx.hw, &payload, &payload_sz) != 0)
        return EXIT_FAILURE;

    sync();

    defer
    {
        if (ctx.ktask)
            mach_port_deallocate(mach_task_self(), ctx.ktask);
    };

    if (vm_attach(&ctx) != 0 || vm_find_kernel(&ctx) != 0 || vm_find_wake_vector(&ctx) != 0)
        return EXIT_FAILURE;

    if (mode == 'p') {
        dump_layout(&ctx.hw);
        printf("kernel:\n"
               "    kbase     = 0x%08x (slide 0x%08x)\n"
               "    wake_hook = 0x%08x (offset +0x%08x)\n",
               (uint32_t)ctx.kbase,
               (uint32_t)(ctx.kbase - ctx.hw.phys_base),
               (uint32_t)ctx.wake_hook,
               (uint32_t)(ctx.wake_hook - ctx.kbase));
        return EXIT_SUCCESS;
    }

    if (dry_run) {
        printf("dry-run ok: %s (%zu bytes) -> phys 0x%08x (virt 0x%08x), hook 0x%08x\n",
               filename,
               payload_sz,
               ctx.hw.load_addr,
               (uint32_t)(ctx.kbase + (ctx.hw.load_addr - ctx.hw.phys_base)),
               (uint32_t)ctx.wake_hook);
        return EXIT_SUCCESS;
    }

    VLOG("ready to stage %s (%zu bytes) -> phys 0x%08x (virt 0x%08x), hook 0x%08x\n",
         filename,
         payload_sz,
         ctx.hw.load_addr,
         (uint32_t)(ctx.kbase + (ctx.hw.load_addr - ctx.hw.phys_base)),
         (uint32_t)ctx.wake_hook);

    if (vm_stage_payload(&ctx, payload, payload_sz) != 0)
        return EXIT_FAILURE;

    if (pm_sleep(master, wake_sec) != 0)
        return EXIT_FAILURE;

    if (vm_arm_wakeup(&ctx) != 0)
        return EXIT_FAILURE;

    sync();
    sync();
    VLOG("armed, jumping to 0x%08x\n", ctx.hw.load_addr);

    return EXIT_SUCCESS;
}
