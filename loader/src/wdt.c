#include <hw_regs.h>
#include <mmio.h>
#include <wdt.h>

[[noreturn]] void wdt_reboot(void)
{
    mmio_write32(WDT_BASE + WDT_REG_CTRL, 0u);
    mmio_write32(WDT_BASE + WDT_REG_INTR, 0u);
    mmio_write32(WDT_BASE + WDT_REG_COUNT, 0u);
    mmio_write32(WDT_BASE + WDT_REG_MODE, WDT_MODE_REBOOT);
    mmio_write32(WDT_BASE + WDT_REG_CTRL, 0u);

    for (;;) {
        __asm__ volatile("wfi");
    }
}
