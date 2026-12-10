#include <gpio.h>
#include <hw_regs.h>
#include <mmio.h>

[[gnu::always_inline]] static inline uintptr_t gpio_pin_addr(uint32_t pin)
{
    return GPIO_BASE + (uintptr_t)pin * 4u;
}

[[gnu::always_inline]] static inline void gpio_rmw(uint32_t pin, uint32_t clr, uint32_t set)
{
    auto addr = gpio_pin_addr(pin);
    mmio_write32(addr, (mmio_read32(addr) & ~clr) | set);
}

void gpio_cfg_input(uint32_t pin)
{
    auto addr = gpio_pin_addr(pin);
    auto reg = mmio_read32(addr);
    auto func = reg & GPIO_FUNC_MASK;
    if (func == GPIO_FUNC_ALT_A || func == GPIO_FUNC_ALT_B)
        func = 0u;

    mmio_write32(addr, (reg & ~GPIO_INPUT_CLR_MASK) | func | GPIO_INPUT_CFG_BIT);
}

void gpio_cfg_alt0(uint32_t pin) { gpio_rmw(pin, GPIO_ALT0_CLR_MASK, GPIO_ALT0_SET_BITS); }

bool gpio_read_active_low(uint32_t pin)
{
    return (mmio_read32(gpio_pin_addr(pin)) & GPIO_DATA_BIT) == 0u;
}

void gpio_write(uint32_t pin, bool high)
{
    gpio_rmw(pin, GPIO_OUTPUT_CLR_MASK, high ? GPIO_OUTPUT_HIGH_BITS : GPIO_OUTPUT_LOW_BITS);
}
