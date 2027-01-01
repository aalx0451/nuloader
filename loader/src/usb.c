#include <hw_regs.h>
#include <mmio.h>
#include <mmu.h>
#include <pmgr.h>
#include <timer.h>
#include <usb.h>

#include <stdcountof.h>
#include <string.h>

constexpr uint32_t DWC_GAHBCFG_GLBLINTRMSK = (1u << 0);
constexpr uint32_t DWC_GAHBCFG_HBST_INCR8 = (0x5u << 1);
constexpr uint32_t DWC_GAHBCFG_DMAEN = (1u << 5);
constexpr uint32_t DWC_GUSBCFG_PHYIF_16 = (1u << 3);
constexpr uint32_t DWC_GUSBCFG_TRDTIM_5 = (5u << 10);
constexpr uint32_t DWC_GRSTCTL_AHBIDLE = (1u << 31);
constexpr uint32_t DWC_GRSTCTL_TXFFLSH = (1u << 5);
constexpr uint32_t DWC_GRSTCTL_CSFTRST = (1u << 0);

constexpr uint32_t DWC_GINT_GINNAKEFF = (1u << 6);
constexpr uint32_t DWC_GINT_GOUTNAKEFF = (1u << 7);
constexpr uint32_t DWC_GINT_USBSUSP = (1u << 11);
constexpr uint32_t DWC_GINT_USBRST = (1u << 12);
constexpr uint32_t DWC_GINT_ENUMDONE = (1u << 13);
constexpr uint32_t DWC_GINT_IEPINT = (1u << 18);
constexpr uint32_t DWC_GINT_OEPINT = (1u << 19);
constexpr uint32_t DWC_GINT_WKUPINT = (1u << 31);

constexpr uint32_t DWC_DCFG_NZSTSOUTHSHK = (1u << 2);
constexpr uint32_t DWC_DCFG_DEVADDR_MASK = (0x7fu << 4);
constexpr uint32_t DWC_DCTL_SFTDISCON = (1u << 1);
constexpr uint32_t DWC_DCTL_SGNPINNAK = (1u << 7);
constexpr uint32_t DWC_DCTL_CGNPINNAK = (1u << 8);
constexpr uint32_t DWC_DCTL_SGOUTNAK = (1u << 9);
constexpr uint32_t DWC_DCTL_CGOUTNAK = (1u << 10);
constexpr uint32_t DWC_DSTS_ENUMSPD_MASK = (3u << 1);

constexpr uint32_t DWC_DIEP_XFERCOMPL = (1u << 0);
constexpr uint32_t DWC_DIEP_EPDISBLD = (1u << 1);
constexpr uint32_t DWC_DIEP_AHBERR = (1u << 2);
constexpr uint32_t DWC_DIEP_TIMEOUT = (1u << 3);
constexpr uint32_t DWC_DIEP_IEPNAKEFF = (1u << 6);

constexpr uint32_t DWC_DOEP_XFERCOMPL = (1u << 0);
constexpr uint32_t DWC_DOEP_EPDISBLD = (1u << 1);
constexpr uint32_t DWC_DOEP_AHBERR = (1u << 2);
constexpr uint32_t DWC_DOEP_SETUP = (1u << 3);
constexpr uint32_t DWC_DOEP_STUPKTRCVD = (1u << 15);

constexpr uint32_t DWC_DEPCTL_USBACTEP = (1u << 15);
constexpr uint32_t DWC_DEPCTL_STALL = (1u << 21);
constexpr uint32_t DWC_DEPCTL_CNAK = (1u << 26);
constexpr uint32_t DWC_DEPCTL_SNAK = (1u << 27);
constexpr uint32_t DWC_DEPCTL_SETD0PID = (1u << 28);
constexpr uint32_t DWC_DEPCTL_EPDIS = (1u << 30);
constexpr uint32_t DWC_DEPCTL_EPENA = (1u << 31);

constexpr uint32_t EP0_MPS = 64u;
constexpr uint32_t EP0_TX_CAP = 256u;
constexpr uint32_t EP0_OUT_ACCUM_CAP = 2048u;
constexpr uint32_t BULK_MPS_HS = 512u;
constexpr uint32_t BULK_MPS_FS = 64u;
constexpr uint32_t SER_TX_RING_CAP = 4096u;

constexpr uint8_t REQ_GET_STATUS = 0x00u;
constexpr uint8_t REQ_CLEAR_FEATURE = 0x01u;
constexpr uint8_t REQ_SET_FEATURE = 0x03u;
constexpr uint8_t REQ_SET_ADDRESS = 0x05u;
constexpr uint8_t REQ_GET_DESCRIPTOR = 0x06u;
constexpr uint8_t REQ_GET_CONFIGURATION = 0x08u;
constexpr uint8_t REQ_SET_CONFIGURATION = 0x09u;
constexpr uint8_t REQ_GET_INTERFACE = 0x0au;
constexpr uint8_t REQ_SET_INTERFACE = 0x0bu;

constexpr uint8_t DT_DEVICE = 1u;
constexpr uint8_t DT_CONFIG = 2u;
constexpr uint8_t DT_STRING = 3u;
constexpr uint8_t DT_DEV_QUAL = 6u;
constexpr uint8_t DT_OTHER_SPD = 7u;

constexpr uint32_t EP0_OUT_NONE = 0u;
constexpr uint32_t EP0_OUT_DFU = 1u;
constexpr uint32_t EP0_OUT_VENDOR = 2u;
constexpr uint32_t EP0_OUT_CDC_LINE = 3u;

constexpr uint8_t CDC_REQ_SET_LINE_CODING = 0x20u;
constexpr uint8_t CDC_REQ_GET_LINE_CODING = 0x21u;
constexpr uint8_t CDC_REQ_SET_CONTROL_LINE_STATE = 0x22u;
constexpr uint8_t CDC_REQ_SEND_BREAK = 0x23u;

typedef struct {
    usb_callbacks_t cb;
    void *ctx;
    const char *serial_str;
    const char *nonce_str;
    uint8_t *ep0_rx_buf;
    uint8_t *ep0_tx_buf;
    uint8_t *ep1_tx_buf;
    uint8_t *ep2_rx_buf;
    usb_mode_t mode;
    usb_speed_t speed;
    uint32_t core_rev;
    uint32_t max_dma_size;
    uint32_t max_pkt_cnt;
    uint32_t ep0_tx_total;
    uint32_t ep0_tx_sent;
    uint32_t ep0_tx_chunk;
    uint32_t ep0_out_kind;
    uint32_t ep0_out_expected;
    uint32_t ep0_out_got;
    uint32_t bulk_rx_base;
    uint32_t bulk_rx_cap;
    uint32_t bulk_rx_got;
    uint32_t bulk_rx_chunk;
    uint32_t bulk_rx_pkts;
    uint32_t ser_tx_head;
    uint32_t ser_tx_tail;
    uint16_t vendor_cmd_id;
    uint16_t last_cmd_id;
    uint8_t setup_buf[8];
    uint8_t dev_addr;
    uint8_t active_cfg;
    uint8_t serial_alt;
    bool active;
    bool configured;
    bool cable_connected;
    bool setup_valid;
    bool ep0_tx_active;
    bool ep0_tx_need_zlp;
    bool ep0_out_data_phase;
    bool vendor_blind;
    bool bulk_rx_active;
    bool serial_active;
    bool ep1_tx_busy;
    bool ep1_tx_need_zlp;
    bool cdc_dtr;
    uint8_t cdc_line_coding[7];
    uint8_t pad[1];
} usb_state_t;

static_assert(sizeof(usb_state_t) == 200u, "usb_state_t padding check");

typedef struct {
    uint8_t ep0_rx[EP0_MPS];
    uint8_t ep0_tx[EP0_TX_CAP];
    uint8_t ep1_tx[BULK_MPS_HS];
    uint8_t ep2_rx[BULK_MPS_HS];
} usb_dma_arena_t;

static_assert(sizeof(usb_dma_arena_t) % 64u == 0u);

[[gnu::section(".noinit")]] static uint32_t g_usb_dma_raw[(sizeof(usb_dma_arena_t) + 64u) / 4u];
[[gnu::section(".noinit")]] static uint8_t g_ep0_out_accum[EP0_OUT_ACCUM_CAP + 1u];
[[gnu::section(".noinit")]] static uint8_t g_ser_tx_ring[SER_TX_RING_CAP];
static usb_state_t g_usb;

static inline uint16_t le16(const void *p)
{
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
static inline uint32_t otg_rd(uint32_t reg) { return mmio_read32(USBOTG_BASE + reg); }
static inline void otg_wr(uint32_t reg, uint32_t val) { mmio_write32(USBOTG_BASE + reg, val); }
static inline void otg_set(uint32_t reg, uint32_t bits) { otg_wr(reg, otg_rd(reg) | bits); }
static inline void otg_clr(uint32_t reg, uint32_t bits) { otg_wr(reg, otg_rd(reg) & ~bits); }

static void otg_wait(uint32_t reg, uint32_t mask, uint32_t want, uint32_t us)
{
    for (auto t = timer_timeout_start_us(us); !timer_timeout_expired(t);)
        if ((otg_rd(reg) & mask) == want)
            break;
}

static void u_log(const char *msg)
{
    if (g_usb.cb.on_event != nullptr)
        g_usb.cb.on_event(msg, g_usb.ctx);
}

static inline uint32_t bulk_mps()
{
    return (g_usb.speed == USB_SPEED_FULL) ? BULK_MPS_FS : BULK_MPS_HS;
}

static void usb_ps_disable(uint32_t ps_id)
{
    uintptr_t addr = PMGR_BASE + PMGR_PS_OFFSET + (uintptr_t)ps_id * 4u;
    mmio_write32(addr, mmio_read32(addr) & ~PMGR_PS_TARGET_MASK);
    for (auto t = timer_timeout_start_us(50'000u); !timer_timeout_expired(t);) {
        uint32_t s = mmio_read32(addr);
        if (((s ^ (s >> PMGR_PS_ACTUAL_SHIFT)) & PMGR_PS_TARGET_MASK) == 0u)
            break;
    }
}

static void usb_phy_up()
{
    pmgr_ps_enable(PMGR_PS_UPERF);
    pmgr_ps_enable(PMGR_PS_USBOTG0);
    pmgr_ps_enable(PMGR_PS_USBPHY);
    pmgr_clk_ensure_enabled(PMGR_CLK_UPERF);
    pmgr_clk_ensure_enabled(PMGR_CLK_USBPHY);

    mmio_write32(CDIO_WIDGETS_BASE + CDIO_REG_UPERF_RTLIMIT, 0x0000'0404u);
    mmio_write32(CDIO_WIDGETS_BASE + CDIO_REG_UPERF_WTLIMIT, 0x0000'0404u);
    mmio_write32(CDIO_WIDGETS_BASE + CDIO_REG_UPERF_WGATHER, 0x0000'0100u);
    mmio_write32(UPERF_WIDGETS_BASE + UPERF_REG_OTG_QOS, 0x0101'0101u);
    mmio_write32(UPERF_WIDGETS_BASE + UPERF_REG_OTG_CACHE, 0x0102'0102u);

    otg_clr(USBOTG_REG_PCGCCTL, 0x3u);
    timer_delay_us(100u);

    mmio_write32(USBPHY_BASE + USBPHY_REG_USBHOSTSET,
                 mmio_read32(USBPHY_BASE + USBPHY_REG_USBHOSTSET) | (1u << 9));
    mmio_write32(USBPHY_BASE + USBPHY_REG_PHYPWR, 0x06u);
    mmio_write32(USBPHY_BASE + USBPHY_REG_UVLDCON, 0x04u);
    mmio_write32(USBPHY_BASE + USBPHY_REG_UOTGTUNE1, USBPHY_S5L8940X_TUNE1);
    mmio_write32(USBPHY_BASE + USBPHY_REG_UOTGTUNE2, USBPHY_S5L8940X_TUNE2);
    timer_delay_us(10u);

    uint32_t phycon = mmio_read32(USBPHY_BASE + USBPHY_REG_PHYCON);
    mmio_write32(USBPHY_BASE + USBPHY_REG_PHYCON, (phycon & ~3u) | 1u);

    uint32_t rst = mmio_read32(USBPHY_BASE + USBPHY_REG_URSTCON);
    mmio_write32(USBPHY_BASE + USBPHY_REG_URSTCON, rst | 1u);
    timer_delay_us(20u);
    mmio_write32(USBPHY_BASE + USBPHY_REG_URSTCON, rst & ~1u);
    timer_delay_us(1'000u);
}

static void usb_phy_pullup(bool en)
{
    uint32_t v = mmio_read32(USBPHY_BASE + USBPHY_REG_UVLDCON);
    mmio_write32(USBPHY_BASE + USBPHY_REG_UVLDCON, en ? (v | (1u << 1)) : (v & ~(1u << 1)));
}

static bool usb_phy_cable() { return (mmio_read32(USBPHY_BASE + USBPHY_REG_UCONDET) & 1u) != 0u; }

static void otg_disable_in_ep(uint32_t ep, uint32_t fifo)
{
    if ((otg_rd(USBOTG_REG_DIEPCTL(ep)) & DWC_DEPCTL_EPENA) == 0u)
        return;
    otg_wr(USBOTG_REG_GINTSTS, DWC_GINT_GINNAKEFF);
    otg_set(USBOTG_REG_DCTL, DWC_DCTL_SGNPINNAK);
    otg_wait(USBOTG_REG_GINTSTS, DWC_GINT_GINNAKEFF, DWC_GINT_GINNAKEFF, 3'000u);
    otg_wr(USBOTG_REG_GINTSTS, DWC_GINT_GINNAKEFF);

    otg_set(USBOTG_REG_DIEPCTL(ep), DWC_DEPCTL_SNAK);
    otg_wait(USBOTG_REG_DIEPINT(ep), DWC_DIEP_IEPNAKEFF, DWC_DIEP_IEPNAKEFF, 3'000u);
    otg_set(USBOTG_REG_DIEPCTL(ep), DWC_DEPCTL_EPDIS | DWC_DEPCTL_SNAK);
    otg_wait(USBOTG_REG_DIEPINT(ep), DWC_DIEP_EPDISBLD, DWC_DIEP_EPDISBLD, 3'000u);
    otg_wr(USBOTG_REG_DIEPINT(ep), 0x7fu);

    otg_wr(USBOTG_REG_GRSTCTL, (fifo << 6) | DWC_GRSTCTL_TXFFLSH);
    otg_wait(USBOTG_REG_GRSTCTL, DWC_GRSTCTL_TXFFLSH, 0u, 3'000u);
    otg_set(USBOTG_REG_DCTL, DWC_DCTL_CGNPINNAK);
}

static void otg_disable_out_ep(uint32_t ep)
{
    if ((otg_rd(USBOTG_REG_DOEPCTL(ep)) & DWC_DEPCTL_EPENA) == 0u)
        return;
    otg_wr(USBOTG_REG_GINTSTS, DWC_GINT_GOUTNAKEFF);
    otg_set(USBOTG_REG_DCTL, DWC_DCTL_SGOUTNAK);
    otg_wait(USBOTG_REG_GINTSTS, DWC_GINT_GOUTNAKEFF, DWC_GINT_GOUTNAKEFF, 3'000u);
    otg_wr(USBOTG_REG_GINTSTS, DWC_GINT_GOUTNAKEFF);

    otg_set(USBOTG_REG_DOEPCTL(ep), DWC_DEPCTL_EPDIS | DWC_DEPCTL_SNAK);
    otg_wait(USBOTG_REG_DOEPINT(ep), DWC_DOEP_EPDISBLD, DWC_DOEP_EPDISBLD, 3'000u);
    otg_wr(USBOTG_REG_DOEPINT(ep), 0xffffu);
    otg_set(USBOTG_REG_DCTL, DWC_DCTL_CGOUTNAK);
}

static void otg_arm_ep0_out(bool data_phase)
{
    otg_wr(USBOTG_REG_DOEPTSIZ(0u), (1u << 29) | (1u << 19) | EP0_MPS);
    mmu_dcache_clean_invalidate_range(g_usb.ep0_rx_buf, EP0_MPS);
    otg_wr(USBOTG_REG_DOEPDMA(0u), (uint32_t)(uintptr_t)g_usb.ep0_rx_buf);
    otg_set(USBOTG_REG_DOEPCTL(0u), DWC_DEPCTL_EPENA | (data_phase ? DWC_DEPCTL_CNAK : 0u));
}

static void otg_kick_ep0_in()
{
    uint32_t rem = g_usb.ep0_tx_total - g_usb.ep0_tx_sent;
    uint32_t chunk = (rem > EP0_MPS) ? EP0_MPS : rem;
    g_usb.ep0_tx_chunk = chunk;

    uintptr_t addr = (uintptr_t)(g_usb.ep0_tx_buf + g_usb.ep0_tx_sent);
    if (chunk > 0u)
        mmu_dcache_clean_invalidate_range((void *)addr, (chunk + 63u) & ~63u);
    otg_wr(USBOTG_REG_DIEPDMA(0u), (uint32_t)addr);
    otg_wr(USBOTG_REG_DIEPTSIZ(0u), (1u << 19) | chunk);
    otg_set(USBOTG_REG_DIEPCTL(0u), DWC_DEPCTL_EPENA | DWC_DEPCTL_CNAK);
}

static void otg_ep0_send(const void *data, uint32_t data_len, uint16_t host_wlen)
{
    otg_disable_in_ep(0u, 0u);
    uint32_t actual = (data_len < (uint32_t)host_wlen) ? data_len : (uint32_t)host_wlen;
    if (actual > EP0_TX_CAP)
        actual = EP0_TX_CAP;
    if (actual > 0u && data != nullptr)
        memcpy(g_usb.ep0_tx_buf, data, actual);
    g_usb.ep0_tx_total = actual;
    g_usb.ep0_tx_sent = 0u;
    g_usb.ep0_tx_need_zlp =
        (actual > 0u) && ((actual % EP0_MPS) == 0u) && ((uint32_t)host_wlen > actual);
    g_usb.ep0_tx_active = true;
    otg_kick_ep0_in();
}

static void otg_ep0_send_zlp()
{
    otg_disable_in_ep(0u, 0u);
    g_usb.ep0_tx_total = g_usb.ep0_tx_sent = 0u;
    g_usb.ep0_tx_need_zlp = false;
    g_usb.ep0_tx_active = true;
    otg_kick_ep0_in();
}

static void otg_ep0_wait_zlp()
{
    for (auto t = timer_timeout_start_us(15'000u);
         g_usb.ep0_tx_active && !timer_timeout_expired(t);) {
        uint32_t di = otg_rd(USBOTG_REG_DIEPINT(0u));
        if (di & DWC_DIEP_XFERCOMPL) {
            otg_wr(USBOTG_REG_DIEPINT(0u), di);
            g_usb.ep0_tx_active = false;
            break;
        }
    }
}

static void otg_ep0_stall()
{
    otg_disable_in_ep(0u, 0u);
    g_usb.ep0_tx_active = g_usb.ep0_out_data_phase = false;
    g_usb.ep0_out_kind = EP0_OUT_NONE;
    otg_set(USBOTG_REG_DIEPCTL(0u), DWC_DEPCTL_STALL);
}

static void otg_arm_bulk_out_ep4()
{
    if (!g_usb.bulk_rx_active)
        return;
    if (g_usb.bulk_rx_got >= g_usb.bulk_rx_cap) {
        g_usb.bulk_rx_active = false;
        return;
    }
    uint32_t mps = bulk_mps();
    uint32_t rem = g_usb.bulk_rx_cap - g_usb.bulk_rx_got;
    uint32_t max_chunk = g_usb.max_dma_size & ~(mps - 1u);
    uint32_t max_pkts_bytes = g_usb.max_pkt_cnt * mps;
    if (max_chunk > max_pkts_bytes)
        max_chunk = max_pkts_bytes;
    if (max_chunk == 0u) {
        g_usb.bulk_rx_active = false;
        return;
    }

    uint32_t chunk = (rem > max_chunk) ? max_chunk : rem;
    uint32_t pkts = (chunk + mps - 1u) / mps;
    chunk = pkts * mps;

    g_usb.bulk_rx_chunk = chunk;
    g_usb.bulk_rx_pkts = pkts;

    uint32_t dst = g_usb.bulk_rx_base + g_usb.bulk_rx_got;
    mmu_dcache_clean_invalidate_range((void *)(uintptr_t)dst, (chunk + 63u) & ~63u);
    otg_wr(USBOTG_REG_DOEPDMA(4u), dst);
    otg_wr(USBOTG_REG_DOEPTSIZ(4u), (pkts << 19) | chunk);
    otg_set(USBOTG_REG_DOEPCTL(4u), DWC_DEPCTL_EPENA | DWC_DEPCTL_CNAK);
}

static void otg_arm_serial_out_ep2()
{
    if (!g_usb.serial_active)
        return;
    uint32_t mps = bulk_mps();
    mmu_dcache_clean_invalidate_range(g_usb.ep2_rx_buf, (mps + 63u) & ~63u);
    otg_wr(USBOTG_REG_DOEPDMA(2u), (uint32_t)(uintptr_t)g_usb.ep2_rx_buf);
    otg_wr(USBOTG_REG_DOEPTSIZ(2u), (1u << 19) | mps);
    otg_set(USBOTG_REG_DOEPCTL(2u), DWC_DEPCTL_EPENA | DWC_DEPCTL_CNAK);
}

static void otg_kick_ep1_tx()
{
    if (!g_usb.serial_active || g_usb.ep1_tx_busy)
        return;
    if (g_usb.ser_tx_head == g_usb.ser_tx_tail) {
        if (!g_usb.ep1_tx_need_zlp)
            return;
        g_usb.ep1_tx_need_zlp = false;
        g_usb.ep1_tx_busy = true;
        otg_wr(USBOTG_REG_DIEPDMA(1u), (uint32_t)(uintptr_t)g_usb.ep1_tx_buf);
        otg_wr(USBOTG_REG_DIEPTSIZ(1u), (1u << 19) | 0u);
        otg_set(USBOTG_REG_DIEPCTL(1u), DWC_DEPCTL_EPENA | DWC_DEPCTL_CNAK);
        return;
    }
    uint32_t mps = bulk_mps(), n = 0u;
    while (n < mps && g_usb.ser_tx_tail != g_usb.ser_tx_head) {
        g_usb.ep1_tx_buf[n++] = g_ser_tx_ring[g_usb.ser_tx_tail];
        g_usb.ser_tx_tail = (g_usb.ser_tx_tail + 1u) % SER_TX_RING_CAP;
    }
    if (n == 0u)
        return;
    g_usb.ep1_tx_need_zlp =
        (g_usb.mode == USB_MODE_ACM) && (n == mps) && (g_usb.ser_tx_tail == g_usb.ser_tx_head);
    g_usb.ep1_tx_busy = true;
    mmu_dcache_clean_invalidate_range(g_usb.ep1_tx_buf, (n + 63u) & ~63u);
    otg_wr(USBOTG_REG_DIEPDMA(1u), (uint32_t)(uintptr_t)g_usb.ep1_tx_buf);
    otg_wr(USBOTG_REG_DIEPTSIZ(1u), (1u << 19) | n);
    otg_set(USBOTG_REG_DIEPCTL(1u), DWC_DEPCTL_EPENA | DWC_DEPCTL_CNAK);
}

static void otg_activate_bulk_in(uint32_t ep, uint32_t fifo, uint32_t fifo_addr)
{
    otg_wr(USBOTG_REG_DPTXFSIZ(fifo), (256u << 16) | fifo_addr);
    otg_wr(USBOTG_REG_DIEPCTL(ep),
           DWC_DEPCTL_SETD0PID | DWC_DEPCTL_SNAK | (fifo << 22) | (2u << 18) | DWC_DEPCTL_USBACTEP |
               bulk_mps());
    otg_set(USBOTG_REG_DAINTMSK, 1u << ep);
}

static void otg_activate_intr_in(uint32_t ep, uint32_t fifo, uint32_t fifo_addr, uint32_t mps)
{
    otg_wr(USBOTG_REG_DPTXFSIZ(fifo), (16u << 16) | fifo_addr);
    otg_wr(USBOTG_REG_DIEPCTL(ep),
           DWC_DEPCTL_SETD0PID | DWC_DEPCTL_SNAK | (fifo << 22) | (3u << 18) | DWC_DEPCTL_USBACTEP |
               mps);
    otg_set(USBOTG_REG_DAINTMSK, 1u << ep);
}

static void otg_activate_bulk_out(uint32_t ep)
{
    otg_wr(USBOTG_REG_DOEPCTL(ep),
           DWC_DEPCTL_SETD0PID | DWC_DEPCTL_SNAK | (2u << 18) | DWC_DEPCTL_USBACTEP | bulk_mps());
    otg_set(USBOTG_REG_DAINTMSK, 1u << (16u + ep));
}

static void otg_deactivate_recovery_eps()
{
    g_usb.bulk_rx_active = g_usb.serial_active = g_usb.ep1_tx_busy = false;
    g_usb.ep1_tx_need_zlp = g_usb.cdc_dtr = false;
    g_usb.serial_alt = 0u;
    otg_clr(USBOTG_REG_DAINTMSK,
            (1u << 1) | (1u << 3) | (1u << 5) | (1u << 18) | (1u << 20));
    otg_disable_out_ep(4u);
    otg_disable_in_ep(5u, 2u);
    otg_disable_in_ep(3u, 3u);
    otg_disable_out_ep(2u);
    otg_disable_in_ep(1u, 1u);
}

static void otg_clear_ep_state()
{
    g_usb.speed = USB_SPEED_NONE;
    g_usb.dev_addr = g_usb.active_cfg = 0u;
    g_usb.configured = g_usb.setup_valid = false;
    g_usb.ep0_tx_active = g_usb.ep0_tx_need_zlp = g_usb.ep0_out_data_phase = false;
    g_usb.ep0_out_kind = EP0_OUT_NONE;

    otg_wr(USBOTG_REG_DOEPMSK, 0u);
    otg_wr(USBOTG_REG_DIEPMSK, 0u);
    otg_wr(USBOTG_REG_DAINTMSK, 0u);
    for (uint32_t ep = 0u; ep <= 5u; ep++) {
        otg_wr(USBOTG_REG_DIEPINT(ep), 0x7fu);
        otg_wr(USBOTG_REG_DOEPINT(ep), 0xffffu);
    }
}

static void otg_start_controller()
{
    g_usb.bulk_rx_active = g_usb.serial_active = g_usb.ep1_tx_busy = false;
    g_usb.ep1_tx_need_zlp = g_usb.cdc_dtr = false;
    g_usb.serial_alt = 0u;

    uint32_t cfg3 = otg_rd(USBOTG_REG_GHWCFG3);
    g_usb.max_pkt_cnt = (1u << (((cfg3 >> 4) & 7u) + 4u)) - 1u;
    g_usb.max_dma_size = (1u << ((cfg3 & 0xfu) + 11u)) - 1u;

    otg_wr(USBOTG_REG_GRSTCTL, DWC_GRSTCTL_CSFTRST);
    otg_wait(USBOTG_REG_GRSTCTL, DWC_GRSTCTL_CSFTRST, 0u, 500'000u);

    otg_set(USBOTG_REG_DCTL, DWC_DCTL_SFTDISCON);
    otg_wait(USBOTG_REG_GRSTCTL, DWC_GRSTCTL_AHBIDLE, DWC_GRSTCTL_AHBIDLE, 500'000u);

    otg_wr(USBOTG_REG_GAHBCFG,
           DWC_GAHBCFG_DMAEN | DWC_GAHBCFG_HBST_INCR8 | DWC_GAHBCFG_GLBLINTRMSK);
    otg_wr(USBOTG_REG_GUSBCFG, DWC_GUSBCFG_TRDTIM_5 | DWC_GUSBCFG_PHYIF_16);
    otg_wr(USBOTG_REG_DCFG, DWC_DCFG_NZSTSOUTHSHK);

    otg_wr(USBOTG_REG_GINTMSK, 0u);
    otg_clear_ep_state();
    otg_wr(USBOTG_REG_GINTSTS, 0xffff'ffffu);

    g_usb.core_rev = otg_rd(USBOTG_REG_GSNPSID) & 0xffffu;
    otg_wr(USBOTG_REG_GINTMSK, DWC_GINT_USBRST | DWC_GINT_ENUMDONE | DWC_GINT_USBSUSP);

    usb_phy_pullup(true);
    otg_clr(USBOTG_REG_DCTL, DWC_DCTL_SFTDISCON);
}

static void otg_handle_bus_reset()
{
    otg_deactivate_recovery_eps();
    otg_clr(USBOTG_REG_DCFG, DWC_DCFG_DEVADDR_MASK);
    otg_clear_ep_state();

    constexpr uint32_t RX_WORDS = 283u, TX0_WORDS = 256u;
    otg_wr(USBOTG_REG_GRXFSIZ, RX_WORDS);
    otg_wr(USBOTG_REG_GNPTXFSIZ, (TX0_WORDS << 16) | RX_WORDS);
    otg_wr(USBOTG_REG_DOEPCTL(0u), 0u);
    otg_wr(USBOTG_REG_DIEPCTL(0u), 0u);

    otg_wr(USBOTG_REG_GINTMSK,
           DWC_GINT_USBRST | DWC_GINT_ENUMDONE | DWC_GINT_USBSUSP | DWC_GINT_WKUPINT |
               DWC_GINT_OEPINT | DWC_GINT_IEPINT);
    uint32_t doepmsk = DWC_DOEP_SETUP | DWC_DOEP_XFERCOMPL | DWC_DOEP_AHBERR;
    if (g_usb.core_rev >= 0x300au)
        doepmsk |= DWC_DOEP_STUPKTRCVD;
    otg_wr(USBOTG_REG_DOEPMSK, doepmsk);
    otg_wr(USBOTG_REG_DIEPMSK, DWC_DIEP_XFERCOMPL | DWC_DIEP_TIMEOUT | DWC_DIEP_AHBERR);
    otg_wr(USBOTG_REG_DAINTMSK, 1u | (1u << 16));

    otg_arm_ep0_out(false);
    if (g_usb.cb.on_bus_reset != nullptr)
        g_usb.cb.on_bus_reset(g_usb.ctx);
}

static void send_string_desc(const char *ascii, uint16_t host_wlen)
{
    uint8_t desc[EP0_TX_CAP];
    uint32_t slen = (ascii == nullptr) ? 0u : (uint32_t)strlen(ascii);
    if (slen > 126u)
        slen = 126u;
    uint32_t blen = 2u + slen * 2u;
    desc[0] = (uint8_t)blen;
    desc[1] = DT_STRING;
    for (uint32_t i = 0u; i < slen; i++) {
        desc[2u + i * 2u] = (uint8_t)ascii[i];
        desc[2u + i * 2u + 1u] = 0u;
    }
    otg_ep0_send(desc, blen, host_wlen);
}

static bool handle_get_descriptor(uint16_t w_value, uint16_t w_len)
{
    static constexpr uint8_t DFU_CFG[25] = {
        9u, 2u,    25u,   0u,    1u, 1u, 5u,    0x80u, 250u,  9u,    4u,    0u,    0u,
        0u, 0xfeu, 0x01u, 0x00u, 0u, 7u, 0x21u, 0x01u, 0x0au, 0x00u, 0x00u, 0x08u,
    };
    static constexpr uint8_t REC_CFG_TMPL[64] = {
        9u,    2u,    64u,   0u,    2u,    1u, 5u, 0x80u, 250u,  9u,    4u,    0u,    0u,
        2u,    0xfeu, 0x01u, 0x02u, 0u,    7u, 5u, 0x04u, 0x02u, 0x00u, 0x02u, 0u,    7u,
        5u,    0x85u, 0x02u, 0x00u, 0x02u, 0u, 9u, 4u,    1u,    0u,    0u,    0xffu, 0xffu,
        0x51u, 0u,    9u,    4u,    1u,    1u, 2u, 0xffu, 0xffu, 0x51u, 6u,    7u,    5u,
        0x81u, 0x02u, 0x00u, 0x02u, 0u,    7u, 5u, 0x02u, 0x02u, 0x00u, 0x02u, 0u,
    };
    static constexpr uint8_t ACM_CFG_TMPL[67] = {
        9u,    2u,    67u,   0u,    2u,    1u,    0u,    0x80u, 250u,  9u,    4u,    0u,
        0u,    1u,    0x02u, 0x02u, 0x01u, 0u,    5u,    0x24u, 0x00u, 0x10u, 0x01u, 5u,
        0x24u, 0x01u, 0x00u, 0x01u, 4u,    0x24u, 0x02u, 0x02u, 5u,    0x24u, 0x06u, 0x00u,
        0x01u, 7u,    5u,    0x83u, 0x03u, 0x10u, 0x00u, 0x08u, 9u,    4u,    1u,    0u,
        2u,    0x0au, 0x00u, 0x00u, 6u,    7u,    5u,    0x81u, 0x02u, 0x00u, 0x02u, 0x00u,
        7u,    5u,    0x02u, 0x02u, 0x00u, 0x02u, 0x00u,
    };

    uint8_t dtype = (uint8_t)(w_value >> 8), didx = (uint8_t)(w_value & 0xffu);
    bool is_rec = (g_usb.mode == USB_MODE_RECOVERY);
    bool is_acm = (g_usb.mode == USB_MODE_ACM);

    switch (dtype) {
    case DT_DEVICE: {
        uint8_t dev[18] = {
            18u,
            1u,
            0x00u,
            0x02u,
            is_acm ? 0x02u : 0u,
            0u,
            0u,
            64u,
            is_acm ? 0x09u : 0xacu,
            is_acm ? 0x12u : 0x05u,
            is_acm ? 0x01u : (is_rec ? 0x81u : 0x27u),
            is_acm ? 0x00u : 0x12u,
            0u,
            0u,
            2u,
            3u,
            4u,
            1u,
        };
        otg_ep0_send(dev, (uint32_t)sizeof(dev), w_len);
        return true;
    }
    case DT_DEV_QUAL: {
        uint8_t qual[10] = {
            10u,
            6u,
            0x00u,
            0x02u,
            is_acm ? 0x02u : 0u,
            0u,
            0u,
            64u,
            1u,
            0u,
        };
        otg_ep0_send(qual, (uint32_t)sizeof(qual), w_len);
        return true;
    }
    case DT_CONFIG:
    case DT_OTHER_SPD:
        if (is_acm) {
            uint8_t c[67];
            memcpy(c, ACM_CFG_TMPL, sizeof(c));
            c[1] = dtype;
            bool use_fs = (dtype == DT_CONFIG) ? (g_usb.speed == USB_SPEED_FULL)
                                               : (g_usb.speed != USB_SPEED_FULL);
            if (use_fs) {
                c[43] = 16u;
                c[57] = 64u;
                c[58] = 0u;
                c[64] = 64u;
                c[65] = 0u;
            }
            otg_ep0_send(c, (uint32_t)sizeof(c), w_len);
        } else if (!is_rec) {
            uint8_t c[25];
            memcpy(c, DFU_CFG, sizeof(c));
            c[1] = dtype;
            otg_ep0_send(c, (uint32_t)sizeof(c), w_len);
        } else {
            uint8_t c[64];
            memcpy(c, REC_CFG_TMPL, sizeof(c));
            c[1] = dtype;
            bool use_fs = (dtype == DT_CONFIG) ? (g_usb.speed == USB_SPEED_FULL)
                                               : (g_usb.speed != USB_SPEED_FULL);
            if (use_fs) {
                static constexpr uint32_t EP_OFFS[4] = {18u, 25u, 50u, 57u};
                for (size_t i = 0u; i < countof(EP_OFFS); i++) {
                    c[EP_OFFS[i] + 4u] = 64u;
                    c[EP_OFFS[i] + 5u] = 0u;
                }
            }
            otg_ep0_send(c, (uint32_t)sizeof(c), w_len);
        }
        return true;

    case DT_STRING: {
        if (didx == 0u) {
            static constexpr uint8_t LANG[4] = {4u, DT_STRING, 0x09u, 0x04u};
            otg_ep0_send(LANG, 4u, w_len);
            return true;
        }
        const char *s = nullptr;
        if (is_acm) {
            if (didx == 1u)
                s = g_usb.nonce_str;
            else if (didx == 2u)
                s = "nuloader";
            else if (didx == 3u)
                s = "nuloader ACM Shell";
            else if (didx == 4u)
                s = g_usb.serial_str;
            else if (didx == 6u)
                s = "ACM Serial Data";
        } else {
            if (didx == 1u)
                s = g_usb.nonce_str;
            else if (didx == 2u)
                s = "Apple Inc.";
            else if (didx == 3u || didx == 5u)
                s = is_rec ? "Apple Mobile Device (Recovery Mode)"
                           : "Apple Mobile Device (DFU Mode)";
            else if (didx == 4u)
                s = g_usb.serial_str;
            else if (didx == 6u && is_rec)
                s = "Apple USB Serial Interface";
        }
        if (s == nullptr)
            return false;
        send_string_desc(s, w_len);
        return true;
    }
    default:
        return false;
    }
}

static void handle_standard_setup(uint8_t bm_req,
                                  uint8_t b_req,
                                  uint16_t w_val,
                                  uint16_t w_idx,
                                  uint16_t w_len)
{
    bool d2h = (bm_req & 0x80u) != 0u;
    uint8_t recip = bm_req & 0x1fu;

    if (d2h) {
        switch (b_req) {
        case REQ_GET_DESCRIPTOR: {
            const char *str_override = nullptr;
            if (g_usb.mode == USB_MODE_DFU && (w_val >> 8) == DT_STRING &&
                g_usb.cb.on_string_req != nullptr) {
                if (!g_usb.cb.on_string_req(
                        (uint8_t)(w_val & 0xffu), w_idx, w_len, &str_override, g_usb.ctx)) {
                    otg_ep0_stall();
                    return;
                }
            }
            if (str_override != nullptr) {
                send_string_desc(str_override, w_len);
                g_usb.ep0_out_data_phase = true;
                return;
            }
            if (handle_get_descriptor(w_val, w_len)) {
                g_usb.ep0_out_data_phase = true;
                return;
            }
            break;
        }
        case REQ_GET_CONFIGURATION:
            otg_ep0_send(&g_usb.active_cfg, 1u, w_len);
            g_usb.ep0_out_data_phase = true;
            return;
        case REQ_GET_INTERFACE: {
            uint8_t alt = (w_idx == 1u) ? g_usb.serial_alt : 0u;
            otg_ep0_send(&alt, 1u, w_len);
            g_usb.ep0_out_data_phase = true;
            return;
        }
        case REQ_GET_STATUS: {
            uint8_t st[2] = {};
            if (recip == 2u) {
                uint32_t ep = w_idx & 0x0fu;
                if (ep > 5u)
                    break;
                uint32_t reg = (w_idx & 0x80u) ? USBOTG_REG_DIEPCTL(ep) : USBOTG_REG_DOEPCTL(ep);
                st[0] = (otg_rd(reg) & DWC_DEPCTL_STALL) ? 1u : 0u;
            }
            otg_ep0_send(st, 2u, w_len);
            g_usb.ep0_out_data_phase = true;
            return;
        }
        default:
            break;
        }
    } else {
        switch (b_req) {
        case REQ_SET_ADDRESS:
            g_usb.dev_addr = (uint8_t)(w_val & 0x7fu);
            otg_wr(USBOTG_REG_DCFG,
                   (otg_rd(USBOTG_REG_DCFG) & ~DWC_DCFG_DEVADDR_MASK) |
                       ((uint32_t)g_usb.dev_addr << 4));
            otg_ep0_send_zlp();
            g_usb.ep0_out_data_phase = false;
            return;

        case REQ_SET_CONFIGURATION: {
            uint8_t new_cfg = (uint8_t)(w_val & 0xffu);
            bool was_cfg = g_usb.configured;
            g_usb.active_cfg = new_cfg;
            g_usb.configured = (new_cfg != 0u);
            if (g_usb.mode == USB_MODE_ACM) {
                if (g_usb.configured && !was_cfg) {
                    otg_disable_in_ep(3u, 3u);
                    otg_disable_out_ep(2u);
                    otg_disable_in_ep(1u, 1u);
                    otg_activate_bulk_in(1u, 1u, 539u);
                    otg_activate_bulk_out(2u);
                    otg_activate_intr_in(3u, 3u, 795u, 16u);
                    g_usb.serial_active = true;
                    g_usb.ep1_tx_busy = false;
                    g_usb.ep1_tx_need_zlp = false;
                    g_usb.cdc_dtr = false;
                    g_usb.ser_tx_head = g_usb.ser_tx_tail = 0u;
                    otg_arm_serial_out_ep2();
                    u_log("usb: acm configured");
                } else if (g_usb.configured && was_cfg) {
                    if (!g_usb.ep1_tx_busy)
                        otg_set(USBOTG_REG_DIEPCTL(1u), DWC_DEPCTL_SETD0PID);
                    otg_set(USBOTG_REG_DOEPCTL(2u), DWC_DEPCTL_SETD0PID);
                    otg_set(USBOTG_REG_DIEPCTL(3u), DWC_DEPCTL_SETD0PID);
                } else if (!g_usb.configured && was_cfg) {
                    if (g_usb.cdc_dtr && g_usb.cb.on_serial_state != nullptr)
                        g_usb.cb.on_serial_state(false, g_usb.ctx);
                    otg_deactivate_recovery_eps();
                    u_log("usb: unconfigured");
                }
            } else if (g_usb.mode == USB_MODE_RECOVERY) {
                if (g_usb.configured && !was_cfg) {
                    otg_activate_bulk_out(4u);
                    otg_activate_bulk_in(5u, 2u, 795u);
                    u_log("usb: configured");
                } else if (g_usb.configured && was_cfg) {
                    if (!g_usb.bulk_rx_active)
                        otg_set(USBOTG_REG_DOEPCTL(4u), DWC_DEPCTL_SETD0PID);
                    otg_set(USBOTG_REG_DIEPCTL(5u), DWC_DEPCTL_SETD0PID);
                } else if (!g_usb.configured && was_cfg) {
                    otg_deactivate_recovery_eps();
                    u_log("usb: unconfigured");
                }
            } else if (g_usb.configured != was_cfg) {
                u_log(g_usb.configured ? "usb: configured" : "usb: unconfigured");
            }
            otg_ep0_send_zlp();
            g_usb.ep0_out_data_phase = false;
            return;
        }

        case REQ_SET_INTERFACE:
            if ((w_idx == 0u && w_val == 0u) ||
                (g_usb.mode == USB_MODE_ACM && w_idx == 1u && w_val == 0u)) {
                otg_ep0_send_zlp();
                g_usb.ep0_out_data_phase = false;
                return;
            }
            if (g_usb.mode == USB_MODE_RECOVERY && w_idx == 1u && w_val <= 1u) {
                g_usb.serial_alt = (uint8_t)w_val;
                if (w_val == 1u) {
                    if (!g_usb.serial_active) {
                        otg_disable_out_ep(2u);
                        otg_disable_in_ep(1u, 1u);
                        otg_activate_bulk_in(1u, 1u, 539u);
                        otg_activate_bulk_out(2u);
                        g_usb.serial_active = true;
                        g_usb.ep1_tx_busy = false;
                        g_usb.ser_tx_head = g_usb.ser_tx_tail = 0u;
                        otg_arm_serial_out_ep2();
                        u_log("usb: serial opened");
                        if (g_usb.cb.on_serial_state != nullptr)
                            g_usb.cb.on_serial_state(true, g_usb.ctx);
                    } else {
                        if (!g_usb.ep1_tx_busy)
                            otg_set(USBOTG_REG_DIEPCTL(1u), DWC_DEPCTL_SETD0PID);
                        otg_set(USBOTG_REG_DOEPCTL(2u), DWC_DEPCTL_SETD0PID);
                    }
                } else if (g_usb.serial_active) {
                    g_usb.serial_active = false;
                    otg_clr(USBOTG_REG_DAINTMSK, (1u << 1) | (1u << 18));
                    otg_disable_out_ep(2u);
                    otg_disable_in_ep(1u, 1u);
                    u_log("usb: serial closed");
                    if (g_usb.cb.on_serial_state != nullptr)
                        g_usb.cb.on_serial_state(false, g_usb.ctx);
                }
                otg_ep0_send_zlp();
                g_usb.ep0_out_data_phase = false;
                return;
            }
            break;

        case REQ_CLEAR_FEATURE:
            if (recip == 2u && w_val == 0u) {
                uint32_t ep = w_idx & 0x0fu;
                if (ep > 5u)
                    break;
                uint32_t reg = (w_idx & 0x80u) ? USBOTG_REG_DIEPCTL(ep) : USBOTG_REG_DOEPCTL(ep);
                otg_wr(reg, (otg_rd(reg) | DWC_DEPCTL_SETD0PID) & ~DWC_DEPCTL_STALL);
                otg_ep0_send_zlp();
                g_usb.ep0_out_data_phase = false;
                return;
            }
            break;

        case REQ_SET_FEATURE:
            if (recip == 2u && w_val == 0u && (w_idx & 0x0fu) == 0u) {
                otg_ep0_stall();
                return;
            }
            break;

        default:
            break;
        }
    }
    otg_ep0_stall();
}

static void handle_dfu_setup(uint8_t bm_req, uint8_t b_req, uint16_t w_len)
{
    bool d2h = (bm_req & 0x80u) != 0u;
    if (!d2h) {
        if (b_req == 1u) {
            if (w_len == 0u) {
                bool ok = (g_usb.cb.on_dfu_eof == nullptr) || g_usb.cb.on_dfu_eof(g_usb.ctx);
                g_usb.ep0_out_data_phase = false;
                if (ok)
                    otg_ep0_send_zlp();
                else
                    otg_ep0_stall();
                return;
            }
            bool ok = false;
            uint8_t err = 0x0fu;
            if (g_usb.cb.on_dfu_dnload_start != nullptr)
                g_usb.cb.on_dfu_dnload_start((uint32_t)w_len, &ok, &err, g_usb.ctx);
            if (!ok || (uint32_t)w_len > EP0_OUT_ACCUM_CAP) {
                otg_ep0_stall();
                return;
            }
            g_usb.ep0_out_kind = EP0_OUT_DFU;
            g_usb.ep0_out_expected = (uint32_t)w_len;
            g_usb.ep0_out_got = 0u;
            g_usb.ep0_out_data_phase = true;
            return;
        }
        if (b_req == 4u || b_req == 6u) {
            if (g_usb.cb.on_dfu_reset_state != nullptr)
                g_usb.cb.on_dfu_reset_state(b_req == 6u, g_usb.ctx);
            g_usb.ep0_out_data_phase = false;
            otg_ep0_send_zlp();
            return;
        }
    } else {
        if (b_req == 5u && g_usb.cb.on_dfu_getstate != nullptr) {
            uint8_t st = g_usb.cb.on_dfu_getstate(g_usb.ctx);
            otg_ep0_send(&st, 1u, w_len);
            g_usb.ep0_out_data_phase = true;
            return;
        }
        if (b_req == 3u && g_usb.cb.on_dfu_getstatus != nullptr) {
            uint32_t poll_ms = 1u;
            uint8_t status = 0u;
            uint8_t st = g_usb.cb.on_dfu_getstatus(&poll_ms, &status, g_usb.ctx);
            uint8_t rsp[6] = {
                status,
                (uint8_t)poll_ms,
                (uint8_t)(poll_ms >> 8),
                (uint8_t)(poll_ms >> 16),
                st,
                0u,
            };
            otg_ep0_send(rsp, 6u, w_len);
            g_usb.ep0_out_data_phase = true;
            return;
        }
    }
    otg_ep0_stall();
}

static void handle_vendor_setup(uint8_t bm_req,
                                uint8_t b_req,
                                uint16_t w_val,
                                uint16_t w_idx,
                                uint16_t w_len)
{
    bool d2h = (bm_req & 0x80u) != 0u;
    uint8_t recip = bm_req & 0x1fu;

    if (!d2h && recip == 1u && w_idx == 0u && w_val == 0u) {
        otg_disable_out_ep(4u);
        g_usb.bulk_rx_active = false;
        uint32_t addr = 0u, cap = 0u;
        if (g_usb.cb.on_bulk_rx_start != nullptr)
            g_usb.cb.on_bulk_rx_start(g_usb.ctx, &addr, &cap);
        if (addr != 0u && cap > 0u) {
            g_usb.bulk_rx_base = addr;
            g_usb.bulk_rx_cap = cap;
            g_usb.bulk_rx_got = 0u;
            g_usb.bulk_rx_active = true;
            otg_arm_bulk_out_ep4();
        }
        otg_ep0_send_zlp();
        g_usb.ep0_out_data_phase = false;
        return;
    }

    if (recip == 0u && !d2h && (b_req == 0u || b_req == 1u)) {
        if (w_len == 0u || w_len > 512u) {
            otg_ep0_stall();
            return;
        }
        g_usb.vendor_cmd_id = w_val;
        g_usb.vendor_blind = (b_req == 1u);
        g_usb.ep0_out_kind = EP0_OUT_VENDOR;
        g_usb.ep0_out_expected = (uint32_t)w_len;
        g_usb.ep0_out_got = 0u;
        g_usb.ep0_out_data_phase = true;
        return;
    }

    if (recip == 0u && d2h && w_len > 0u && w_val == g_usb.last_cmd_id) {
        const char *res = (g_usb.cb.on_get_cmd_result != nullptr)
                              ? g_usb.cb.on_get_cmd_result(w_val, g_usb.ctx)
                              : nullptr;
        if (res != nullptr) {
            otg_ep0_send(res, (uint32_t)strlen(res) + 1u, w_len);
            g_usb.ep0_out_data_phase = true;
            return;
        }
    }

    otg_ep0_stall();
}

static void handle_cdc_setup(uint8_t bm_req, uint8_t b_req, uint16_t w_val, uint16_t w_len)
{
    bool d2h = (bm_req & 0x80u) != 0u;
    if (!d2h && b_req == CDC_REQ_SET_LINE_CODING && w_len == 7u) {
        g_usb.ep0_out_kind = EP0_OUT_CDC_LINE;
        g_usb.ep0_out_expected = 7u;
        g_usb.ep0_out_got = 0u;
        g_usb.ep0_out_data_phase = true;
        return;
    }
    if (d2h && b_req == CDC_REQ_GET_LINE_CODING && w_len > 0u) {
        otg_ep0_send(g_usb.cdc_line_coding, 7u, w_len);
        g_usb.ep0_out_data_phase = true;
        return;
    }
    if (!d2h && b_req == CDC_REQ_SET_CONTROL_LINE_STATE && w_len == 0u) {
        bool dtr = (w_val & 1u) != 0u;
        bool changed = (dtr != g_usb.cdc_dtr);
        g_usb.cdc_dtr = dtr;
        otg_ep0_send_zlp();
        g_usb.ep0_out_data_phase = false;
        if (changed && g_usb.cb.on_serial_state != nullptr)
            g_usb.cb.on_serial_state(dtr, g_usb.ctx);
        return;
    }
    if (!d2h && b_req == CDC_REQ_SEND_BREAK) {
        otg_ep0_send_zlp();
        g_usb.ep0_out_data_phase = false;
        return;
    }
    otg_ep0_stall();
}

static void otg_handle_setup(const uint8_t pkt[8])
{
    uint8_t bm_req = pkt[0], b_req = pkt[1], rtype = bm_req & 0x60u;
    uint16_t w_val = le16(pkt + 2u), w_idx = le16(pkt + 4u), w_len = le16(pkt + 6u);

    if (rtype == 0x00u)
        handle_standard_setup(bm_req, b_req, w_val, w_idx, w_len);
    else if (rtype == 0x20u && g_usb.mode == USB_MODE_DFU && (bm_req & 0x1fu) == 1u && w_idx == 0u)
        handle_dfu_setup(bm_req, b_req, w_len);
    else if (rtype == 0x20u && g_usb.mode == USB_MODE_ACM && (bm_req & 0x1fu) == 1u && w_idx == 0u)
        handle_cdc_setup(bm_req, b_req, w_val, w_len);
    else if (rtype == 0x40u && g_usb.mode == USB_MODE_RECOVERY)
        handle_vendor_setup(bm_req, b_req, w_val, w_idx, w_len);
    else
        otg_ep0_stall();
}

static void otg_handle_ep0_data(uint32_t rcvd)
{
    if (!g_usb.ep0_out_data_phase || g_usb.ep0_out_kind == EP0_OUT_NONE) {
        g_usb.ep0_out_data_phase = false;
        return;
    }

    uint32_t space = g_usb.ep0_out_expected - g_usb.ep0_out_got;
    uint32_t take = (rcvd < space) ? rcvd : space;
    if (take > 0u) {
        memcpy(g_ep0_out_accum + g_usb.ep0_out_got, g_usb.ep0_rx_buf, take);
        g_usb.ep0_out_got += take;
    }

    if (g_usb.ep0_out_got < g_usb.ep0_out_expected && rcvd == EP0_MPS) {
        g_usb.ep0_out_data_phase = true;
        return;
    }

    uint32_t kind = g_usb.ep0_out_kind, got = g_usb.ep0_out_got, exp = g_usb.ep0_out_expected;
    g_usb.ep0_out_kind = EP0_OUT_NONE;
    g_usb.ep0_out_expected = g_usb.ep0_out_got = 0u;
    g_usb.ep0_out_data_phase = false;

    if (kind == EP0_OUT_DFU) {
        bool ok = false;
        uint8_t err = 0x09u;
        if (got == exp && g_usb.cb.on_dfu_dnload_chunk != nullptr)
            g_usb.cb.on_dfu_dnload_chunk(g_ep0_out_accum, got, &ok, &err, g_usb.ctx);
        if (ok)
            otg_ep0_send_zlp();
        else
            otg_ep0_stall();
    } else if (kind == EP0_OUT_VENDOR) {
        g_ep0_out_accum[got] = '\0';
        const char *cmd = (const char *)g_ep0_out_accum;
        if (g_usb.vendor_blind) {
            otg_ep0_send_zlp();
            otg_ep0_wait_zlp();
            if (g_usb.cb.on_vendor_cmd != nullptr)
                g_usb.cb.on_vendor_cmd(g_usb.vendor_cmd_id, cmd, true, g_usb.ctx);
        } else {
            bool ok = (g_usb.cb.on_vendor_cmd != nullptr) &&
                      g_usb.cb.on_vendor_cmd(g_usb.vendor_cmd_id, cmd, false, g_usb.ctx);
            if (ok) {
                g_usb.last_cmd_id = g_usb.vendor_cmd_id;
                otg_ep0_send_zlp();
            } else {
                otg_ep0_stall();
            }
        }
    } else if (kind == EP0_OUT_CDC_LINE) {
        if (got == 7u) {
            memcpy(g_usb.cdc_line_coding, g_ep0_out_accum, 7u);
            otg_ep0_send_zlp();
        } else {
            otg_ep0_stall();
        }
    }
}

static void otg_handle_in_ep(uint32_t ep)
{
    uint32_t diepint = otg_rd(USBOTG_REG_DIEPINT(ep));
    otg_wr(USBOTG_REG_DIEPINT(ep), diepint);

    if (ep == 0u) {
        if ((diepint & DWC_DIEP_XFERCOMPL) != 0u && g_usb.ep0_tx_active) {
            g_usb.ep0_tx_sent += g_usb.ep0_tx_chunk;
            if (g_usb.ep0_tx_sent < g_usb.ep0_tx_total) {
                otg_kick_ep0_in();
            } else if (g_usb.ep0_tx_need_zlp) {
                g_usb.ep0_tx_need_zlp = false;
                g_usb.ep0_tx_total = g_usb.ep0_tx_sent = 0u;
                otg_kick_ep0_in();
            } else {
                g_usb.ep0_tx_active = false;
            }
        }
        if ((diepint & DWC_DIEP_TIMEOUT) != 0u && g_usb.ep0_tx_active) {
            otg_disable_in_ep(0u, 0u);
            otg_kick_ep0_in();
        }
        return;
    }

    if (ep == 1u && (diepint & DWC_DIEP_XFERCOMPL) != 0u) {
        g_usb.ep1_tx_busy = false;
        otg_kick_ep1_tx();
    }
}

static void otg_handle_out_ep(uint32_t ep)
{
    uint32_t doepint = otg_rd(USBOTG_REG_DOEPINT(ep));
    otg_wr(USBOTG_REG_DOEPINT(ep), doepint);

    if (ep == 0u) {
        mmu_dcache_invalidate_range(g_usb.ep0_rx_buf, EP0_MPS);
        bool is_setup = (g_usb.core_rev < 0x300au) ? ((doepint & DWC_DOEP_SETUP) != 0u)
                                                   : ((doepint & DWC_DOEP_STUPKTRCVD) != 0u);
        bool is_data = !is_setup && ((doepint & DWC_DOEP_XFERCOMPL) != 0u);
        if (is_setup) {
            memcpy(g_usb.setup_buf, g_usb.ep0_rx_buf, 8u);
            g_usb.setup_valid = true;
        }
        if ((doepint & DWC_DOEP_SETUP) != 0u && g_usb.setup_valid) {
            g_usb.setup_valid = false;
            if (g_usb.ep0_out_kind == EP0_OUT_DFU && g_usb.ep0_out_got > 0u &&
                g_usb.ep0_out_got < g_usb.ep0_out_expected &&
                g_usb.cb.on_dfu_partial_abort != nullptr) {
                g_usb.cb.on_dfu_partial_abort(
                    g_ep0_out_accum, g_usb.ep0_out_got, g_usb.ep0_out_expected, g_usb.ctx);
            }
            if (g_usb.ep0_out_kind != EP0_OUT_NONE) {
                g_usb.ep0_out_kind = EP0_OUT_NONE;
                g_usb.ep0_out_expected = g_usb.ep0_out_got = 0u;
                g_usb.ep0_out_data_phase = false;
            }
            g_usb.ep0_tx_active = false;
            g_usb.ep0_tx_need_zlp = false;
            otg_handle_setup(g_usb.setup_buf);
        } else if (is_data) {
            uint32_t rem = otg_rd(USBOTG_REG_DOEPTSIZ(0u)) & 0x7fu;
            otg_handle_ep0_data((rem <= EP0_MPS) ? (EP0_MPS - rem) : 0u);
        }
        if (g_usb.active)
            otg_arm_ep0_out(g_usb.ep0_out_data_phase);
        return;
    }

    if (ep == 2u && (doepint & DWC_DOEP_XFERCOMPL) != 0u && g_usb.serial_active) {
        uint32_t mps = bulk_mps();
        uint32_t rem = otg_rd(USBOTG_REG_DOEPTSIZ(2u)) & 0x7ffffu;
        uint32_t got = (rem <= mps) ? (mps - rem) : 0u;
        if (got > 0u) {
            mmu_dcache_invalidate_range(g_usb.ep2_rx_buf, (got + 63u) & ~63u);
            if (g_usb.cb.on_serial_rx != nullptr)
                g_usb.cb.on_serial_rx(g_usb.ep2_rx_buf, got, g_usb.ctx);
        }
        otg_arm_serial_out_ep2();
        return;
    }

    if (ep == 4u && (doepint & DWC_DOEP_XFERCOMPL) != 0u && g_usb.bulk_rx_active) {
        uint32_t mps = bulk_mps(), tsiz = otg_rd(USBOTG_REG_DOEPTSIZ(4u));
        uint32_t rem = tsiz & 0x7ffffu;
        uint32_t got = (rem <= g_usb.bulk_rx_chunk) ? (g_usb.bulk_rx_chunk - rem) : 0u;
        if (got > 0u) {
            mmu_dcache_invalidate_range((void *)(uintptr_t)(g_usb.bulk_rx_base + g_usb.bulk_rx_got),
                                        (got + 63u) & ~63u);
            g_usb.bulk_rx_got += got;
        }

        uint32_t mod = got % mps;
        bool done = (got == 0u) || (got < g_usb.bulk_rx_chunk && mod != 0u) ||
                    (g_usb.bulk_rx_got >= g_usb.bulk_rx_cap);
        if (!done && mod == 0u) {
            uint32_t pktcnt_rem = (tsiz >> 19) & 0x3ffu;
            uint32_t pkts_used =
                (pktcnt_rem <= g_usb.bulk_rx_pkts) ? (g_usb.bulk_rx_pkts - pktcnt_rem) : 0u;
            if (pkts_used > 0u && (got / mps) == (pkts_used - 1u))
                done = true;
        }

        if (done) {
            g_usb.bulk_rx_active = false;
            const uint8_t *p = (const uint8_t *)(uintptr_t)g_usb.bulk_rx_base;
            bool err_pkt = (g_usb.bulk_rx_got == 4u && p[0] == 0xfbu && p[3] == 0xfau);
            if (g_usb.cb.on_bulk_rx_done != nullptr)
                g_usb.cb.on_bulk_rx_done(g_usb.bulk_rx_got, err_pkt, g_usb.ctx);
        } else {
            otg_arm_bulk_out_ep4();
        }
    }
}

void usb_init(usb_mode_t mode,
              const char *serial_str,
              const char *nonce_str,
              const usb_callbacks_t *cb,
              void *ctx)
{
    auto *dma = (usb_dma_arena_t *)(void *)__builtin_align_up(g_usb_dma_raw, 64);

    memset_explicit(&g_usb, 0, (uint32_t)sizeof(g_usb));
    g_usb.mode = mode;
    g_usb.serial_str = (serial_str != nullptr) ? serial_str : "";
    g_usb.nonce_str = (nonce_str != nullptr) ? nonce_str : "";
    if (cb != nullptr)
        g_usb.cb = *cb;
    g_usb.ctx = ctx;
    g_usb.ep0_rx_buf = dma->ep0_rx;
    g_usb.ep0_tx_buf = dma->ep0_tx;
    g_usb.ep1_tx_buf = dma->ep1_tx;
    g_usb.ep2_rx_buf = dma->ep2_rx;
    static constexpr uint8_t DEFAULT_LINE_CODING[7] = {
        0x00u,
        0xc2u,
        0x01u,
        0x00u,
        0x00u,
        0x00u,
        0x08u,
    };
    memcpy(g_usb.cdc_line_coding, DEFAULT_LINE_CODING, sizeof(DEFAULT_LINE_CODING));
    g_usb.active = true;

    usb_phy_up();
    otg_start_controller();
    g_usb.cable_connected = usb_phy_cable();
}

void usb_poll()
{
    if (!g_usb.active)
        return;

    bool cable = usb_phy_cable();
    if (cable != g_usb.cable_connected) {
        g_usb.cable_connected = cable;
        u_log(cable ? "usb: cable connected" : "usb: cable disconnected");
        if (!cable || !g_usb.configured)
            otg_start_controller();
    }

    uint32_t gintsts = otg_rd(USBOTG_REG_GINTSTS);
    uint32_t clear_bits = gintsts & ~(DWC_GINT_OEPINT | DWC_GINT_IEPINT);
    if (clear_bits != 0u)
        otg_wr(USBOTG_REG_GINTSTS, clear_bits);

    if ((gintsts & DWC_GINT_USBSUSP) != 0u && !usb_phy_cable()) {
        g_usb.cable_connected = false;
        otg_start_controller();
        return;
    }

    if (gintsts & DWC_GINT_USBRST)
        otg_handle_bus_reset();

    if (gintsts & DWC_GINT_ENUMDONE) {
        uint32_t enumspd = (otg_rd(USBOTG_REG_DSTS) & DWC_DSTS_ENUMSPD_MASK) >> 1;
        g_usb.speed = (enumspd == 0u) ? USB_SPEED_HIGH : USB_SPEED_FULL;
        u_log((g_usb.speed == USB_SPEED_HIGH) ? "usb: high-speed" : "usb: full-speed");
    }

    if (gintsts & (DWC_GINT_IEPINT | DWC_GINT_OEPINT)) {
        uint32_t daint = otg_rd(USBOTG_REG_DAINT);
        uint32_t in_b = daint & 0x3fu, out_b = (daint >> 16) & 0x3fu;
        for (uint32_t ep = 0u; ep <= 5u && g_usb.active; ep++) {
            if (in_b & (1u << ep))
                otg_handle_in_ep(ep);
            if (out_b & (1u << ep))
                otg_handle_out_ep(ep);
        }
    }
}

void usb_quiesce()
{
    if (!g_usb.active)
        return;
    g_usb.active = g_usb.serial_active = g_usb.bulk_rx_active = false;
    g_usb.ep1_tx_need_zlp = g_usb.cdc_dtr = false;

    otg_set(USBOTG_REG_DCTL, DWC_DCTL_SFTDISCON);
    usb_phy_pullup(false);

    mmio_write32(USBPHY_BASE + USBPHY_REG_PHYPWR, 0x1fu);
    mmio_write32(USBPHY_BASE + USBPHY_REG_URSTCON,
                 mmio_read32(USBPHY_BASE + USBPHY_REG_URSTCON) | 1u);
    timer_delay_us(1'000u);

    usb_ps_disable(PMGR_PS_USBOTG0);
    usb_ps_disable(PMGR_PS_USBPHY);
}

void usb_serial_write(const void *data, uint32_t len)
{
    if (!g_usb.active || !g_usb.serial_active || data == nullptr || len == 0u)
        return;
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t i = 0u; i < len; i++) {
        uint32_t next = (g_usb.ser_tx_head + 1u) % SER_TX_RING_CAP;
        if (next == g_usb.ser_tx_tail)
            g_usb.ser_tx_tail = (g_usb.ser_tx_tail + 1u) % SER_TX_RING_CAP;
        g_ser_tx_ring[g_usb.ser_tx_head] = p[i];
        g_usb.ser_tx_head = next;
    }
    otg_kick_ep1_tx();
}

uint32_t usb_serial_tx_free()
{
    if (!g_usb.active || !g_usb.serial_active)
        return 0u;
    uint32_t used = (g_usb.ser_tx_head + SER_TX_RING_CAP - g_usb.ser_tx_tail) % SER_TX_RING_CAP;
    return (SER_TX_RING_CAP - 1u) - used;
}

bool usb_serial_active() { return g_usb.serial_active; }
bool usb_serial_dtr() { return g_usb.cdc_dtr; }
bool usb_cable_connected() { return g_usb.cable_connected; }
bool usb_is_configured() { return g_usb.configured; }
usb_speed_t usb_get_speed() { return g_usb.speed; }
uint32_t usb_core_rev() { return g_usb.core_rev; }
