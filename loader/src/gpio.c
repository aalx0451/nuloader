#include <gpio.h>
#include <hw_regs.h>
#include <mmio.h>

static inline __attribute__((always_inline)) uintptr_t gpio_pin_addr(uint32_t pin)
{
    return GPIO_BASE + (uintptr_t)pin * 4u;
}

void gpio_cfg_input(uint32_t pin)
{
    auto addr = gpio_pin_addr(pin);
    auto reg = mmio_read32(addr);
    auto func = reg & GPIO_FUNC_MASK;

    if (func == GPIO_FUNC_ALT_A || func == GPIO_FUNC_ALT_B) {
        func = 0u;
    }

    reg = (reg & ~GPIO_INPUT_CLR_MASK) | func | GPIO_INPUT_CFG_BIT;
    mmio_write32(addr, reg);
}

void gpio_cfg_alt0(uint32_t pin)
{
    auto addr = gpio_pin_addr(pin);
    auto reg = mmio_read32(addr);

    reg = (reg & ~GPIO_ALT0_CLR_MASK) | GPIO_ALT0_SET_BITS;
    mmio_write32(addr, reg);
}

bool gpio_read_active_low(uint32_t pin)
{
    return (mmio_read32(gpio_pin_addr(pin)) & GPIO_DATA_BIT) == 0u;
}

void gpio_write(uint32_t pin, bool high)
{
    auto addr = gpio_pin_addr(pin);
    auto reg = mmio_read32(addr);

    reg = (reg & ~GPIO_OUTPUT_CLR_MASK) | (high ? GPIO_OUTPUT_HIGH_BITS : GPIO_OUTPUT_LOW_BITS);
    mmio_write32(addr, reg);
}
