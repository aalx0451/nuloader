#include <mmu.h>

constexpr uint32_t L1_SECT_STRONGLY_ORDERED_XN = 0x0c12u; // TEX=000, C=0, B=0, AP=11, XN=1
constexpr uint32_t L1_SECT_NORMAL_NC = 0x1c02u;           // TEX=001, C=0, B=0, AP=11, S=0
constexpr uint32_t L1_SECT_NORMAL_WBWA = 0x1c0eu;         // TEX=001, C=1, B=1, AP=11, S=0

[[gnu::section(".noinit")]] static uint32_t g_ttb_storage[8192];

void mmu_init()
{
    __asm__ volatile("mrc p15, 0, r0, c1, c0, 0\n"
                     "tst r0, #5\n"
                     "beq 3f\n"
                     "bic r0, r0, #4\n"
                     "mcr p15, 0, r0, c1, c0, 0\n"
                     "dsb sy\n"
                     "isb\n"
                     "mov r1, #0\n"
                     "mcr p15, 2, r1, c0, c0, 0\n"
                     "isb\n"
                     "mrc p15, 1, r1, c0, c0, 0\n"
                     "and r2, r1, #7\n"
                     "add r2, r2, #4\n"
                     "ubfx r3, r1, #3, #10\n"
                     "clz r4, r3\n"
                     "ubfx r5, r1, #13, #15\n"
                     "1: mov r6, r5\n"
                     "2: lsl r12, r3, r4\n"
                     "lsl r1, r6, r2\n"
                     "orr r12, r12, r1\n"
                     "mcr p15, 0, r12, c7, c14, 2\n"
                     "subs r6, r6, #1\n"
                     "bge 2b\n"
                     "subs r3, r3, #1\n"
                     "bge 1b\n"
                     "dsb sy\n"
                     "bic r0, r0, #1\n"
                     "mcr p15, 0, r0, c1, c0, 0\n"
                     "dsb sy\n"
                     "isb\n"
                     "3:\n"
                     "mov r1, #0\n"
                     "mcr p15, 2, r1, c0, c0, 0\n"
                     "isb\n"
                     "mrc p15, 1, r1, c0, c0, 0\n"
                     "and r2, r1, #7\n"
                     "add r2, r2, #4\n"
                     "ubfx r3, r1, #3, #10\n"
                     "clz r4, r3\n"
                     "ubfx r5, r1, #13, #15\n"
                     "4: mov r6, r5\n"
                     "5: lsl r12, r3, r4\n"
                     "lsl r1, r6, r2\n"
                     "orr r12, r12, r1\n"
                     "mcr p15, 0, r12, c7, c6, 2\n"
                     "subs r6, r6, #1\n"
                     "bge 5b\n"
                     "subs r3, r3, #1\n"
                     "bge 4b\n"
                     "mov r1, #0\n"
                     "mcr p15, 0, r1, c7, c5, 0\n"
                     "mcr p15, 0, r1, c7, c5, 6\n"
                     "mcr p15, 0, r1, c8, c7, 0\n"
                     "dsb sy\n"
                     "isb\n"
                     :
                     :
                     : "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r12", "cc", "memory");

    uintptr_t raw_addr = (uintptr_t)g_ttb_storage;
    uintptr_t ttb_addr = (raw_addr + 0x3fffu) & ~(uintptr_t)0x3fffu;
    uint32_t *ttb = &g_ttb_storage[(ttb_addr - raw_addr) >> 2];

    for (uint32_t mb = 0u; mb < 4096u; mb++) {
        uint32_t base = mb << 20;
        uint32_t attr = L1_SECT_STRONGLY_ORDERED_XN;
        if (mb >= 0x800u && mb < 0x9f6u) {
            attr = L1_SECT_NORMAL_WBWA;
        } else if (mb >= 0x9f6u && mb < 0xa00u) {
            attr = L1_SECT_NORMAL_NC;
        }
        ttb[mb] = base | attr;
    }

    uint32_t ttb_val = (uint32_t)ttb_addr | 0x48u;
    __asm__ volatile("dsb sy\n"
                     "mov r1, #0\n"
                     "mcr p15, 0, r1, c2, c0, 2\n"
                     "mov r1, #1\n"
                     "mcr p15, 0, r1, c3, c0, 0\n"
                     "mcr p15, 0, %0, c2, c0, 0\n"
                     "mov r1, #0\n"
                     "mcr p15, 0, r1, c8, c7, 0\n"
                     "mcr p15, 0, r1, c7, c5, 0\n"
                     "mcr p15, 0, r1, c7, c5, 6\n"
                     "dsb sy\n"
                     "isb\n"
                     "mrc p15, 0, r0, c1, c0, 0\n"
                     "bic r0, r0, #0x30000000\n"
                     "bic r0, r0, #0x42000000\n"
                     "bic r0, r0, #0x00002000\n"
                     "bic r0, r0, #0x00000002\n"
                     "orr r0, r0, #0x00001800\n"
                     "orr r0, r0, #0x00000005\n"
                     "mcr p15, 0, r0, c1, c0, 0\n"
                     "dsb sy\n"
                     "isb\n"
                     :
                     : "r"(ttb_val)
                     : "r0", "r1", "cc", "memory");
}

[[gnu::naked]] bool mmu_quiesce_l1_and_pl310()
{
    // Entire L1-disable -> L1-clean/inv -> PL310-clean/inv -> sync -> PL310-off
    // sequence runs in caller-saved registers only (no stack or DRAM traffic).
    __asm__ volatile("movw r0, #0x0000\n"
                     "movt r0, #0x3e00\n"
                     "ldr ip, [r0, #0x100]\n" // PL310_REG_CTRL
                     "tst ip, #1\n"
                     "moveq r0, #1\n"
                     "bxeq lr\n"
                     "cpsid aif\n"
                     "mrc p15, 0, ip, c1, c0, 0\n" // SCTLR
                     "tst ip, #4\n"
                     "beq 3f\n"
                     "bic ip, ip, #4\n" // clear SCTLR.C
                     "mcr p15, 0, ip, c1, c0, 0\n"
                     "dsb sy\n"
                     "isb\n"
                     "mov r0, #0\n"
                     "mcr p15, 2, r0, c0, c0, 0\n" // CSSELR = L1 D-cache
                     "isb\n"
                     "mrc p15, 1, ip, c0, c0, 0\n" // CCSIDR
                     "ubfx r0, ip, #3, #10\n"      // r0 = max way
                     "and r1, ip, #7\n"
                     "add r1, r1, #4\n" // r1 = line shift
                     "clz r2, r0\n"     // r2 = way shift
                     "1:\n"
                     "mrc p15, 1, ip, c0, c0, 0\n" // CCSIDR
                     "ubfx r3, ip, #13, #15\n"     // r3 = max set
                     "2:\n"
                     "lsl ip, r0, r2\n"
                     "orr ip, ip, r3, lsl r1\n"
                     "mcr p15, 0, ip, c7, c14, 2\n" // DCCISW
                     "subs r3, r3, #1\n"
                     "bge 2b\n"
                     "subs r0, r0, #1\n"
                     "bge 1b\n"
                     "dsb sy\n"
                     "3:\n"
                     "movw r0, #0x0000\n"
                     "movt r0, #0x3e00\n"
                     "mov r1, #1\n"           // status = ok
                     "ldr ip, [r0, #0x004]\n" // PL310_REG_TYPE
                     "mov r2, #0x00ff\n"
                     "tst ip, #(1 << 18)\n"
                     "movwne r2, #0xffff\n"
                     "str r2, [r0, #0x7fc]\n" // PL310_REG_CLEAN_INV_WAY
                     "movw r3, #0x4240\n"     // 1,000,000 = 0x000f4240
                     "movt r3, #0x000f\n"
                     "4:\n"
                     "ldr ip, [r0, #0x7fc]\n"
                     "tst ip, r2\n"
                     "beq 5f\n"
                     "subs r3, r3, #1\n"
                     "bne 4b\n"
                     "mov r1, #0\n" // CLEAN_INV_WAY timed out
                     "5:\n"
                     "mov ip, #0\n"
                     "str ip, [r0, #0x730]\n" // PL310_REG_CACHE_SYNC
                     "movw r3, #0x4240\n"
                     "movt r3, #0x000f\n"
                     "6:\n"
                     "ldr ip, [r0, #0x730]\n"
                     "tst ip, #1\n"
                     "beq 7f\n"
                     "subs r3, r3, #1\n"
                     "bne 6b\n"
                     "mov r1, #0\n" // CACHE_SYNC timed out
                     "7:\n"
                     "mov ip, #0\n"
                     "str ip, [r0, #0x100]\n" // PL310_REG_CTRL = 0
                     "ldr ip, [r0, #0x100]\n" // readback barrier
                     "dsb sy\n"
                     "isb\n"
                     "mov r0, r1\n"
                     "bx lr\n");
}

void mmu_dcache_clean_range(const void *addr, uint32_t len)
{
    if (len == 0u)
        return;
    uint64_t p = (uint64_t)(uintptr_t)addr & ~31ull;
    uint64_t end = (uint64_t)(uintptr_t)addr + len;
    if (end > 0x1'0000'0000ull)
        end = 0x1'0000'0000ull;
    while (p < end) {
        uint32_t line = (uint32_t)p;
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" : : "r"(line) : "memory");
        p += 32ull;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

void mmu_dcache_invalidate_range(void *addr, uint32_t len)
{
    if (len == 0u)
        return;
    uint64_t start = (uint64_t)(uintptr_t)addr;
    uint64_t end = start + len;
    if (end > 0x1'0000'0000ull)
        end = 0x1'0000'0000ull;
    uint64_t p = start & ~31ull;
    while (p < end) {
        uint32_t line = (uint32_t)p;
        bool partial = (p < start) || (p + 32ull > end);
        if (partial)
            __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" : : "r"(line) : "memory");
        else
            __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" : : "r"(line) : "memory");
        p += 32ull;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

void mmu_dcache_clean_invalidate_range(void *addr, uint32_t len)
{
    if (len == 0u)
        return;
    uint64_t p = (uint64_t)(uintptr_t)addr & ~31ull;
    uint64_t end = (uint64_t)(uintptr_t)addr + len;
    if (end > 0x1'0000'0000ull)
        end = 0x1'0000'0000ull;
    while (p < end) {
        uint32_t line = (uint32_t)p;
        __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" : : "r"(line) : "memory");
        p += 32ull;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}
