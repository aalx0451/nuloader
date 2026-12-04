#pragma once

#include <stdint.h>

// PMGR
constexpr uintptr_t PMGR_BASE = 0x3f10'0000u;
constexpr uint32_t PMGR_CLK_OFFSET = 0x0038u;
constexpr uint32_t PMGR_PS_OFFSET = 0x1000u;

constexpr uint32_t PMGR_PS_TARGET_MASK = 0x000fu;
constexpr uint32_t PMGR_PS_ACTUAL_SHIFT = 4u;
constexpr uint32_t PMGR_PS_CLEAR_MASK = 0x010fu;
constexpr uint32_t PMGR_PS_ACTIVE = 0x000fu;
constexpr uint32_t PMGR_PS_RESET = (1u << 31);

constexpr uint32_t PMGR_CLK_ENABLE = (1u << 31);
constexpr uint32_t PMGR_CLK_PENDING = (1u << 30);

constexpr uint32_t PMGR_PS_I2C0 = 0x46u;
constexpr uint32_t PMGR_CLK_I2C0_A = 0x12u;
constexpr uint32_t PMGR_CLK_I2C0_B = 0x27u;

// WDT
constexpr uintptr_t WDT_BASE = 0x3f10'3020u;
constexpr uint32_t WDT_REG_CTRL = 0x00u;
constexpr uint32_t WDT_REG_COUNT = 0x04u;
constexpr uint32_t WDT_REG_INTR = 0x08u;
constexpr uint32_t WDT_REG_MODE = 0x0cu;
constexpr uint32_t WDT_MODE_REBOOT = 0x0du;

// Timer
constexpr uintptr_t TIMER_BASE = 0x3f20'0000u;
constexpr uint32_t TIMER_REG_LO = 0x20u;
constexpr uint32_t TIMER_REG_HI = 0x28u;
constexpr uint64_t TIMER_TICKS_PER_US = 24u;

// GPIO
constexpr uintptr_t GPIO_BASE = 0x3fa0'0000u;
constexpr uint32_t GPIO_DATA_BIT = 0x0001u;
constexpr uint32_t GPIO_FUNC_MASK = 0x000eu;
constexpr uint32_t GPIO_FUNC_ALT_A = 0x0002u;
constexpr uint32_t GPIO_FUNC_ALT_B = 0x000eu;
constexpr uint32_t GPIO_INPUT_CLR_MASK = 0x026eu;
constexpr uint32_t GPIO_INPUT_CFG_BIT = 0x0200u;
constexpr uint32_t GPIO_ALT0_CLR_MASK = 0x0260u;
constexpr uint32_t GPIO_ALT0_SET_BITS = 0x0220u;

constexpr uint32_t GPIO_PIN_HOLD = 1u;
constexpr uint32_t GPIO_PIN_VOLUP = 57u;
constexpr uint32_t GPIO_PIN_VOLDOWN = 59u;
constexpr uint32_t GPIO_PIN_I2C0_SDA = 170u;
constexpr uint32_t GPIO_PIN_I2C0_SCL = 171u;

// I2C0
constexpr uintptr_t I2C0_BASE = 0x3320'0000u;
constexpr uint32_t I2C_REG_TX = 0x00u;
constexpr uint32_t I2C_REG_RX = 0x04u;
constexpr uint32_t I2C_REG_STAT = 0x14u;
constexpr uint32_t I2C_REG_CTL = 0x18u;
constexpr uint32_t I2C_REG_CLKCON = 0x1cu;

constexpr uint32_t I2C_CLKCON_DEFAULT = 0x0000'01b2u;
constexpr uint32_t I2C_CTL_ENABLE = 0x0480'0040u;

constexpr uint32_t I2C_STAT_BUSY = 0x1000'0000u;
constexpr uint32_t I2C_STAT_DONE = 0x0800'0000u;
constexpr uint32_t I2C_STAT_ERR_MASK = 0x04a0'0040u;
constexpr uint32_t I2C_STAT_WAIT_MASK = (I2C_STAT_DONE | I2C_STAT_ERR_MASK);
constexpr uint32_t I2C_STAT_INIT_CLEAR = 0x0aa0'0040u;

constexpr uint32_t I2C_TX_START = 0x0100u;
constexpr uint32_t I2C_TX_STOP = 0x0200u;
constexpr uint32_t I2C_TX_READ = 0x0400u;
constexpr uint32_t I2C_ADDR_RD_BIT = 0x0001u;

constexpr uint32_t I2C_RX_EMPTY = 0x0100u;
constexpr uint32_t I2C_RX_DATA_MASK = 0x00ffu;

// PMU
constexpr uint8_t PMU_I2C_ADDR = 0x3cu;
constexpr uint8_t PMU_REG_BANK = 0x1eu;
constexpr uint8_t PMU_REG_BL_MSB = 0xd0u;
constexpr uint8_t PMU_REG_BL_LSB = 0xd1u;
constexpr uint8_t PMU_REG_BL_EN = 0xd2u;
constexpr uint8_t PMU_REG_BL_CFG = 0xd3u;
