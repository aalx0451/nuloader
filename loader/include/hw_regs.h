#pragma once

#include <stdint.h>

// CHIPID
constexpr uintptr_t CHIPID_BASE = 0x3f50'0000u;
constexpr uint32_t CHIPID_ECIDLO = 0x10u;
constexpr uint32_t CHIPID_ECIDHI = 0x14u;

// PMGR Base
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

constexpr uint32_t PMGR_PS_CPU0 = 0x02u;
constexpr uint32_t PMGR_PS_CPU1 = 0x03u;
constexpr uint32_t PMGR_PS_SCU = 0x04u;
constexpr uint32_t PMGR_PS_L2RAM0 = 0x05u;
constexpr uint32_t PMGR_PS_L2RAM1 = 0x06u;
constexpr uint32_t PMGR_PS_CPU_REGS = 0x07u;
constexpr uint32_t PMGR_PS_UPERF = 0x20u;
constexpr uint32_t PMGR_PS_USBOTG0 = 0x21u;
constexpr uint32_t PMGR_PS_USBPHY = 0x26u;
constexpr uint32_t PMGR_PS_I2C0 = 0x46u;
constexpr uint32_t PMGR_CLK_I2C0_A = 0x12u;
constexpr uint32_t PMGR_CLK_UPERF = 0x19u;
constexpr uint32_t PMGR_CLK_I2C0_B = 0x27u;
constexpr uint32_t PMGR_CLK_USBPHY = 0x2du;

// PLL Registers & Clocks (S5L8940X PMGR 1.10)
constexpr uint32_t PMGR_PLL0_CTL = 0x0000u;
constexpr uint32_t PMGR_PLL0_PARAM = 0x0004u;
constexpr uint32_t PMGR_PLL1_CTL = 0x0008u;
constexpr uint32_t PMGR_PLL1_PARAM = 0x000cu;
constexpr uint32_t PMGR_PLL2_CTL = 0x0010u;
constexpr uint32_t PMGR_PLL2_PARAM = 0x0014u;
constexpr uint32_t PMGR_PLL3_OFFSET = 0x0018u;
constexpr uint32_t PMGR_PLL3_PARAM = 0x001cu;
constexpr uint32_t PMGR_PLL_GATES = 0x0030u;
constexpr uint32_t PMGR_DOUBLER_CTL = 0x0034u;

constexpr uint32_t PMGR_PLL_ENABLE = (1u << 31);
constexpr uint32_t PMGR_PLL_EXT_BYPASS = (1u << 30);
constexpr uint32_t PMGR_PLL_REAL_LOCK = (1u << 29);
constexpr uint32_t PMGR_PLL_LOAD = (1u << 27);
constexpr uint32_t PMGR_PLL_BYPASS = (1u << 23);
constexpr uint32_t PMGR_PLL_BYPASS_MASK = 0x4080'0000u;
constexpr uint32_t PMGR_PLL_BYPASS_HZ = 24'000'000u;
constexpr uint64_t PMGR_PLL_REF_HZ = 48'000'000ull;

constexpr uint32_t PMGR_CPU_CLK_CFG = 0x0038u;
constexpr uint32_t PMGR_MCU_FIXED_CLK_CFG = 0x003cu;
constexpr uint32_t PMGR_MCU_CLK_CFG = 0x0040u;
constexpr uint32_t PMGR_PCLK1_CLK_CFG = 0x0044u;
constexpr uint32_t PMGR_PREDIV0_CLK_CFG = 0x0048u;
constexpr uint32_t PMGR_PREDIV1_CLK_CFG = 0x004cu;
constexpr uint32_t PMGR_PREDIV2_CLK_CFG = 0x0050u;
constexpr uint32_t PMGR_HPERFRT_CLK_CFG = 0x00a4u;
constexpr uint32_t PMGR_HPERFNRT_CLK_CFG = 0x00b0u;
constexpr uint32_t PMGR_IOP_CLK_CFG = 0x00b8u;
constexpr uint32_t PMGR_CDIO_CLK_CFG = 0x00bcu;
constexpr uint32_t PMGR_LPERFS_CLK_CFG = 0x00c0u;
constexpr uint32_t PMGR_PCLK0_CLK_CFG = 0x00c4u;
constexpr uint32_t PMGR_PCLK2_CLK_CFG = 0x00c8u;
constexpr uint32_t PMGR_PCLK3_CLK_CFG = 0x00ccu;

constexpr uint32_t PMGR_PERF_STATE_BASE = 0x0200u;
constexpr uint32_t PMGR_PERF_STATE_CTL = 0x0300u;
constexpr uint32_t PMGR_PERF_STATE_PENDING = 0x00ff'0000u;

constexpr uint32_t PMGR_CPU_CFG = 0x1180u;
constexpr uint32_t PMGR_PWR_GATE_CTL_SET = 0x1200u;
constexpr uint32_t PMGR_PWR_GATE_CTL_CLR = 0x1204u;
constexpr uint32_t PMGR_CORE_OFFLINE_SET = 0x1210u;
constexpr uint32_t PMGR_CORE_OFFLINE_CLR = 0x1214u;
constexpr uint32_t PMGR_WAKE_CORES = 0x1220u;
constexpr uint32_t PMGR_PWR_GATE_TIME_BASE = 0x1238u;

constexpr uint32_t PMGR_EMA_CTL_CPU = 0x2100u;
constexpr uint32_t PMGR_EMA_CTL_SOC = 0x2104u;
constexpr uint32_t PMGR_EMA_CTL_SPIN = (1u << 16);

constexpr uint32_t PMGR_SCRATCH0 = 0x6000u;
constexpr uint32_t PMGR_SCRATCH1 = 0x6004u;
constexpr uint32_t PMGR_SCRATCH14 = 0x6038u;
constexpr uint32_t PMGR_SCRATCH15 = 0x603cu;

constexpr uint32_t PMGR_CLK_DIV_MASK = 0x1fu;
constexpr uint32_t PMGR_CLK_VID0 = 0x09u;
constexpr uint32_t PMGR_CLK_VID1 = 0x0au;
constexpr uint32_t PMGR_CLK_DISP_DIV2 = 0x12u;
constexpr uint32_t PMGR_CLK_MIPI = 0x14u;

constexpr uint32_t PMGR_PS_PERIPH_RT_A = 0x11u;
constexpr uint32_t PMGR_PS_CLCD_A = 0x15u;
constexpr uint32_t PMGR_PS_PERIPH_RT_B = 0x17u;
constexpr uint32_t PMGR_PS_MIPI_DSI = 0x18u;
constexpr uint32_t PMGR_PS_CLCD_B = 0x19u;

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

constexpr uint32_t GPIO_OUTPUT_CLR_MASK = 0x027fu;
constexpr uint32_t GPIO_OUTPUT_LOW_BITS = 0x0212u;
constexpr uint32_t GPIO_OUTPUT_HIGH_BITS = 0x0213u;

constexpr uint32_t GPIO_PIN_LCD_RESET = (0x11u * 8u) + 7u;
constexpr uint32_t GPIO_PIN_LCD_LDO = (0x12u * 8u) + 1u;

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

// PMU (Dialog D1946)
constexpr uint8_t PMU_I2C_ADDR = 0x3cu;
constexpr uint8_t PMU_REG_SYS_CTL2 = 0x1cu;
constexpr uint8_t PMU_REG_BANK = 0x1eu;
constexpr uint8_t PMU_REG_BUCK0 = 0x29u;
constexpr uint8_t PMU_REG_BUCK2 = 0x2bu;
constexpr uint8_t PMU_REG_BUCK_DWI = 0x3bu;
constexpr uint8_t PMU_REG_BL_MSB = 0xd0u;
constexpr uint8_t PMU_REG_BL_LSB = 0xd1u;
constexpr uint8_t PMU_REG_BL_EN = 0xd2u;
constexpr uint8_t PMU_REG_BL_CFG = 0xd3u;

// DRAM & Reserved Memory
constexpr uint32_t DRAM_BASE = 0x8000'0000u;
constexpr uint32_t DRAM_END = 0xa000'0000u;
constexpr uint32_t PRAM_SIZE = 0x4000u;

// VRAM & Display
constexpr uintptr_t VRAM_BASE = 0x9f6f'c000u;
constexpr uint32_t RESERVED_TOP_SIZE = DRAM_END - (uint32_t)VRAM_BASE;
constexpr uint32_t DISPLAY_WIDTH = 1024u;
constexpr uint32_t DISPLAY_HEIGHT = 768u;
constexpr uint32_t DISPLAY_STRIDE = DISPLAY_WIDTH * 4u;
constexpr uint32_t DISPLAY_PIXCLK_HZ = 68'400'000u;

constexpr uint32_t DISPLAY_HFP = 133u;
constexpr uint32_t DISPLAY_HBP = 133u;
constexpr uint32_t DISPLAY_HSYNC = 135u;
constexpr uint32_t DISPLAY_VFP = 10u;
constexpr uint32_t DISPLAY_VBP = 10u;
constexpr uint32_t DISPLAY_VSYNC = 12u;

// DisplayPipe
constexpr uintptr_t DP_BASE = 0x3a10'0000u;
constexpr uint32_t DP_REG_INTR_CLR = 0x102cu;
constexpr uint32_t DP_REG_SIZE = 0x1030u;
constexpr uint32_t DP_REG_ENAB = 0x1038u;
constexpr uint32_t DP_REG_CTL = 0x104cu;
constexpr uint32_t DP_REG_TUNABLE_105C = 0x105cu;

constexpr uint32_t DP_REG_BLEND_CTL = 0x2040u;
constexpr uint32_t DP_REG_TUNABLE_205C = 0x205cu;
constexpr uint32_t DP_REG_TUNABLE_2060 = 0x2060u;
constexpr uint32_t DP_REG_UNDERRUN_COLOR = 0x2064u;
constexpr uint32_t DP_REG_TUNABLE_2068 = 0x2068u;
constexpr uint32_t DP_REG_TUNABLE_2078 = 0x2078u;
constexpr uint32_t DP_REG_TUNABLE_2088 = 0x2088u;

constexpr uint32_t DP_REG_UI0_FMT = 0x4040u;
constexpr uint32_t DP_REG_UI0_ADDR = 0x4044u;
constexpr uint32_t DP_REG_UI0_STRIDE = 0x4048u;
constexpr uint32_t DP_REG_UI0_SRC_XY = 0x404cu;
constexpr uint32_t DP_REG_UI0_SRC_SIZE = 0x4050u;
constexpr uint32_t DP_REG_UI0_DST_XY = 0x4054u;
constexpr uint32_t DP_REG_UI0_DST_SIZE = 0x4058u;
constexpr uint32_t DP_REG_UI0_UNK_405C = 0x405cu;
constexpr uint32_t DP_REG_UI0_UNK_4060 = 0x4060u;
constexpr uint32_t DP_REG_UI0_CLIP_SIZE = 0x4070u;
constexpr uint32_t DP_REG_UI0_SCALE_X_OFF = 0x4080u;
constexpr uint32_t DP_REG_UI0_SCALE_Y_OFF = 0x4084u;
constexpr uint32_t DP_REG_UI0_SCALE_X = 0x4088u;
constexpr uint32_t DP_REG_UI0_SCALE_Y = 0x408cu;
constexpr uint32_t DP_REG_UI0_MMU_EN = 0x4090u;
constexpr uint32_t DP_REG_UI0_UNK_4094 = 0x4094u;

// RGBOUT & DPLINK
constexpr uintptr_t RGBOUT_BASE = 0x3920'0000u;
constexpr uint32_t RGBOUT_REG_CTL = 0x00u;
constexpr uint32_t RGBOUT_REG_CFG = 0x04u;
constexpr uint32_t RGBOUT_REG_UNK_14 = 0x14u;
constexpr uint32_t RGBOUT_REG_UNK_18 = 0x18u;
constexpr uint32_t RGBOUT_REG_GAMMA_EN = 0x2cu;
constexpr uint32_t RGBOUT_REG_GAMMA_ADDR = 0x34u;
constexpr uint32_t RGBOUT_REG_GAMMA_DATA = 0x38u;
constexpr uint32_t RGBOUT_REG_EN = 0x50u;
constexpr uint32_t RGBOUT_REG_POL = 0x54u;
constexpr uint32_t RGBOUT_REG_VTIMING = 0x58u;
constexpr uint32_t RGBOUT_REG_HTIMING = 0x5cu;
constexpr uint32_t RGBOUT_REG_ACTIVESIZE = 0x60u;

constexpr uintptr_t DPLINK_BASE = 0x3930'0000u;
constexpr uint32_t DPLINK_REG_CTL = 0x00u;
constexpr uint32_t DPLINK_REG_CFG = 0x04u;
constexpr uint32_t DPLINK_REG_UNK_10 = 0x10u;

// MIPI DSIM
constexpr uintptr_t MIPI_BASE = 0x3950'0000u;
constexpr uint32_t MIPI_REG_STATUS = 0x00u;
constexpr uint32_t MIPI_REG_SWRST = 0x04u;
constexpr uint32_t MIPI_REG_CLKCTRL = 0x08u;
constexpr uint32_t MIPI_REG_CONFIG = 0x10u;
constexpr uint32_t MIPI_REG_ESCMODE = 0x14u;
constexpr uint32_t MIPI_REG_MDRESOL = 0x18u;
constexpr uint32_t MIPI_REG_MVPORCH = 0x1cu;
constexpr uint32_t MIPI_REG_MHPORCH = 0x20u;
constexpr uint32_t MIPI_REG_MSYNC = 0x24u;
constexpr uint32_t MIPI_REG_SDRESOL = 0x28u;
constexpr uint32_t MIPI_REG_PKTHDR = 0x34u;
constexpr uint32_t MIPI_REG_FIFO_40 = 0x40u;
constexpr uint32_t MIPI_REG_FIFO_44 = 0x44u;
constexpr uint32_t MIPI_REG_PLLCTRL = 0x4cu;
constexpr uint32_t MIPI_REG_INTSRC = 0x2cu;
constexpr uint32_t MIPI_REG_RXFIFO = 0x3cu;

// CDMA & FMI PMGR
constexpr uint32_t PMGR_CLK_CDMA = 0x1eu;
constexpr uint32_t PMGR_CLK_FMI = 0x25u;
constexpr uint32_t PMGR_PS_CDMA = 0x1eu;
constexpr uint32_t PMGR_PS_FMI0 = 0x31u;
constexpr uint32_t PMGR_PS_FMI0_BCH = 0x32u;
constexpr uint32_t PMGR_PS_FMI1 = 0x33u;
constexpr uint32_t PMGR_PS_FMI1_BCH = 0x34u;

// CDMA
constexpr uintptr_t CDMA_BASE = 0x3700'0000u;
constexpr uint32_t CDMA_REG_CLK_EN = 0x00u;
constexpr uint32_t CDMA_CH_STRIDE = 0x1000u;
constexpr uint32_t CDMA_CH_CSR = 0x00u;
constexpr uint32_t CDMA_CH_CFG = 0x04u;
constexpr uint32_t CDMA_CH_FIFO = 0x08u;
constexpr uint32_t CDMA_CH_CNT = 0x0cu;
constexpr uint32_t CDMA_CH_DESC = 0x14u;

// FMI
constexpr uintptr_t FMI0_BASE = 0x3120'0000u;
constexpr uintptr_t FMI1_BASE = 0x3130'0000u;
constexpr uint32_t FMI_FMC_OFF = 0x0004'0000u;
constexpr uint32_t FMI_ECC_OFF = 0x0008'0000u;
constexpr uint32_t FMI_CMD_OFF = 0x000c'0000u;

constexpr uint32_t FMI_REG_CONFIG = 0x00u;
constexpr uint32_t FMI_REG_CONTROL = 0x04u;
constexpr uint32_t FMI_REG_STATUS = 0x08u;
constexpr uint32_t FMI_REG_INT_PEND = 0x0cu;
constexpr uint32_t FMI_REG_INT_EN = 0x10u;
constexpr uint32_t FMI_REG_DATA_BUF = 0x14u;
constexpr uint32_t FMI_REG_META_FIFO = 0x18u;
constexpr uint32_t FMI_REG_DEBUG0 = 0x1cu;
constexpr uint32_t FMI_REG_HW_VERSION = 0x30u;
constexpr uint32_t FMI_REG_DATA_SIZE = 0x34u;

constexpr uint32_t FMC_REG_ON = 0x00u;
constexpr uint32_t FMC_REG_IF_CTRL = 0x08u;
constexpr uint32_t FMC_REG_CE_CTRL = 0x0cu;
constexpr uint32_t FMC_REG_RW_CTRL = 0x10u;
constexpr uint32_t FMC_REG_CMD = 0x14u;
constexpr uint32_t FMC_REG_ADDR0 = 0x18u;
constexpr uint32_t FMC_REG_ADDR1 = 0x1cu;
constexpr uint32_t FMC_REG_ADDRNUM = 0x20u;
constexpr uint32_t FMC_REG_DATANUM = 0x24u;
constexpr uint32_t FMC_REG_INT_MASK = 0x40u;
constexpr uint32_t FMC_REG_STATUS = 0x44u;
constexpr uint32_t FMC_REG_NAND_STAT = 0x48u;
constexpr uint32_t FMC_REG_RBB_CONFIG = 0x4cu;

constexpr uint32_t ECC_REG_CON0 = 0x04u;
constexpr uint32_t ECC_REG_CON1 = 0x08u;
constexpr uint32_t ECC_REG_RESULT = 0x0cu;
constexpr uint32_t ECC_REG_PND = 0x10u;
constexpr uint32_t ECC_REG_MASK = 0x14u;
constexpr uint32_t ECC_REG_FIFO_PTR = 0x2cu;

// USB Bridges & PHY & OTG
constexpr uintptr_t UPERF_WIDGETS_BASE = 0x36e0'0000u;
constexpr uint32_t UPERF_REG_OTG_QOS = 0x14u;
constexpr uint32_t UPERF_REG_OTG_CACHE = 0x18u;

constexpr uintptr_t CDIO_WIDGETS_BASE = 0x3fe0'0000u;
constexpr uint32_t CDIO_REG_UPERF_RTLIMIT = 0x48u;
constexpr uint32_t CDIO_REG_UPERF_WTLIMIT = 0x4cu;
constexpr uint32_t CDIO_REG_UPERF_WGATHER = 0x50u;

constexpr uintptr_t USBPHY_BASE = 0x3600'0000u;
constexpr uint32_t USBPHY_REG_PHYPWR = 0x00u;
constexpr uint32_t USBPHY_REG_PHYCON = 0x04u;
constexpr uint32_t USBPHY_REG_URSTCON = 0x08u;
constexpr uint32_t USBPHY_REG_UVLDCON = 0x1cu;
constexpr uint32_t USBPHY_REG_UCONDET = 0x28u;
constexpr uint32_t USBPHY_REG_UOTGTUNE1 = 0x40u;
constexpr uint32_t USBPHY_REG_UOTGTUNE2 = 0x44u;
constexpr uint32_t USBPHY_REG_USBHOSTSET = 0x60u;
constexpr uint32_t USBPHY_S5L8940X_TUNE1 = 0x0349u;
constexpr uint32_t USBPHY_S5L8940X_TUNE2 = 0x0f13u;

constexpr uintptr_t USBOTG_BASE = 0x3610'0000u;
constexpr uint32_t USBOTG_REG_GAHBCFG = 0x0008u;
constexpr uint32_t USBOTG_REG_GUSBCFG = 0x000cu;
constexpr uint32_t USBOTG_REG_GRSTCTL = 0x0010u;
constexpr uint32_t USBOTG_REG_GINTSTS = 0x0014u;
constexpr uint32_t USBOTG_REG_GINTMSK = 0x0018u;
constexpr uint32_t USBOTG_REG_GRXFSIZ = 0x0024u;
constexpr uint32_t USBOTG_REG_GNPTXFSIZ = 0x0028u;
constexpr uint32_t USBOTG_REG_GSNPSID = 0x0040u;
constexpr uint32_t USBOTG_REG_GHWCFG3 = 0x004cu;
constexpr uint32_t USBOTG_REG_DCFG = 0x0800u;
constexpr uint32_t USBOTG_REG_DCTL = 0x0804u;
constexpr uint32_t USBOTG_REG_DSTS = 0x0808u;
constexpr uint32_t USBOTG_REG_DIEPMSK = 0x0810u;
constexpr uint32_t USBOTG_REG_DOEPMSK = 0x0814u;
constexpr uint32_t USBOTG_REG_DAINT = 0x0818u;
constexpr uint32_t USBOTG_REG_DAINTMSK = 0x081cu;
constexpr uint32_t USBOTG_REG_PCGCCTL = 0x0e00u;

[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DPTXFSIZ(uint32_t fifo)
{
    return 0x0104u + (fifo - 1u) * 4u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DIEPCTL(uint32_t ep)
{
    return 0x0900u + ep * 0x20u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DIEPINT(uint32_t ep)
{
    return 0x0908u + ep * 0x20u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DIEPTSIZ(uint32_t ep)
{
    return 0x0910u + ep * 0x20u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DIEPDMA(uint32_t ep)
{
    return 0x0914u + ep * 0x20u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DOEPCTL(uint32_t ep)
{
    return 0x0b00u + ep * 0x20u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DOEPINT(uint32_t ep)
{
    return 0x0b08u + ep * 0x20u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DOEPTSIZ(uint32_t ep)
{
    return 0x0b10u + ep * 0x20u;
}
[[gnu::always_inline]] static inline uint32_t USBOTG_REG_DOEPDMA(uint32_t ep)
{
    return 0x0b14u + ep * 0x20u;
}
