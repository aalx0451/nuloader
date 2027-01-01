#ifndef NUDFU
# include <boot.h>
# include <config.h>
# include <devicetree.h>
#endif
#include <dfu.h>
#include <display.h>
#include <exec.h>
#ifndef NUDFU
# include <fs.h>
#endif
#include <hw_regs.h>
#include <io.h>
#ifndef NUDFU
# include <macho.h>
#endif
#include <mmio.h>
#include <timer.h>
#include <usb.h>

#include <stdcountof.h>
#include <string.h>

constexpr uint32_t DFU_XFER_SIZE = 2048u;
constexpr uint32_t SRAM_BASE_ADDR = 0x3400'0000u;
constexpr uint32_t SRAM_MAX_SIZE = 0x0004'0000u;
constexpr uint32_t IBEC_BASE_ADDR = 0x9ff0'0000u;
constexpr uint32_t IBEC_MAX_SIZE = 0x000f'c000u;
#ifndef NUDFU
constexpr uint32_t DRAM_LOW_RESERVED_END = 0x8400'0000u;
#endif

constexpr uint32_t DFU_ST_IDLE = 2u;
constexpr uint32_t DFU_ST_DNLOAD_IDLE = 5u;
constexpr uint32_t DFU_ST_MANIFEST_SYNC = 6u;
constexpr uint32_t DFU_ST_MANIFEST = 7u;
constexpr uint32_t DFU_ST_MANIFEST_WAIT_RESET = 8u;
constexpr uint32_t DFU_ST_ERROR = 10u;

constexpr uint8_t DFU_ERR_OK = 0x00u;
constexpr uint8_t DFU_ERR_ADDRESS = 0x08u;
constexpr uint8_t DFU_ERR_STALLEDPKT = 0x0fu;

constexpr uint32_t POWER_HOLD_REBOOT_MS = 600u;

#ifndef NUDFU
constexpr uint32_t ENV_CAP = 24u;
constexpr uint32_t ENV_NAME_LEN = 32u;
constexpr uint32_t ENV_VAL_LEN = 256u;
constexpr uint32_t REC_PIC_MAX_SIZE = 0x0010'0000u;

static constexpr char REC_BANNER[] =
    "\x1b[1;36mnuloader recovery\x1b[0m  \x1b[90m(Power: exit, Hold Power: reboot)\x1b[0m\n";

typedef struct {
    char name[ENV_NAME_LEN];
    char val[ENV_VAL_LEN];
    bool used;
    uint8_t pad[3];
} env_slot_t;
#endif

typedef struct {
    uint32_t rx_base;
    uint32_t rx_cap;
    uint32_t total_rx;
    uint32_t rd_buf;
    uint32_t rd_cap;
    uint32_t rd_size;
    uint32_t dt_buf;
    uint32_t dt_cap;
    uint32_t dt_size;
    uint32_t work_buf;
    uint32_t work_cap;
    uint32_t ticket_size;
    uint32_t ser_len;
    uint32_t pending_addr;
    uint32_t pending_len;
    uint32_t dfu_state;
    uint8_t ticket_hash[20];
    uint8_t dfu_status;
    bool dfu_done;
    bool dfu_rx_started;
    bool has_ticket_hash;
    bool pending_bootx;
    bool pending_go;
    bool pending_fsboot;
    bool pending_reboot;
    char ser_line[512];
} usb_session_ctx_t;

static_assert(sizeof(usb_session_ctx_t) == 604u, "usb_session_ctx_t padding check");

typedef struct {
    uint32_t spray_hits;
    bool blocked;
    bool reported;
    bool last_cable;
    uint8_t pad;
} checkm8_guard_t;

static usb_session_ctx_t g_ctx;
static checkm8_guard_t g_cm8;
#ifndef NUDFU
static macho_image_t g_pending_img;
static uint32_t g_rec_bg;
static uint32_t g_rec_pic_buf;
static uint32_t g_rec_pic_len;
[[gnu::section(".noinit")]] static env_slot_t g_env[ENV_CAP];
[[gnu::section(".noinit")]] static uint8_t g_lzss_win[4096u + 17u];
#endif
static char g_serial_str[128];
static char g_nonce_str[64];
#ifndef NUDFU
static bool g_ser_ignore_lf;
#endif

static inline uint32_t le32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
static inline uint32_t be32(const void *p) { return __builtin_bswap32(le32(p)); }
#ifndef NUDFU
static inline bool eq_ci(const char *a, const char *b) { return !strcasecmp(a, b); }
#endif

static void append_hex(char *dst, uint32_t cap, uint64_t val, uint32_t digits, bool upper)
{
    const char *hex = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    uint32_t pos = (dst == nullptr) ? 0u : (uint32_t)strlen(dst);
    for (uint32_t i = digits; i-- > 0u && pos + 1u < cap;)
        dst[pos++] = hex[(uint32_t)((val >> (i * 4u)) & 0xfu)];
    if (pos < cap)
        dst[pos] = '\0';
}

#ifndef NUDFU
static bool parse_u32(const char *s, uint32_t *out)
{
    if (s == nullptr || *s == '\0')
        return false;
    uint32_t base = 10u, val = 0u;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16u;
        s += 2;
    }
    if (*s == '\0')
        return false;

    for (; *s != '\0'; s++) {
        char c = *s;
        uint8_t lc = (uint8_t)c | 0x20u;
        uint32_t d = 0u;
        if (c >= '0' && c <= '9')
            d = (uint32_t)(c - '0');
        else if (base == 16u && lc >= 'a' && lc <= 'f')
            d = (uint32_t)(lc - 'a') + 10u;
        else
            return false;

        if (val > (0xffff'ffffu - d) / base)
            return false;
        val = val * base + d;
    }
    *out = val;
    return true;
}
#endif

static void sha1_transform(uint32_t state[5], const uint8_t blk[64])
{
    uint32_t w[80];
    for (uint32_t i = 0u; i < 16u; i++)
        w[i] = be32(blk + i * 4u);
    for (uint32_t i = 16u; i < 80u; i++)
        w[i] = __builtin_rotateleft32(w[i - 3u] ^ w[i - 8u] ^ w[i - 14u] ^ w[i - 16u], 1u);

    uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
    for (uint32_t i = 0u; i < 80u; i++) {
        uint32_t f, k;
        if (i < 20u) {
            f = (b & c) | ((~b) & d);
            k = 0x5a82'7999u;
        } else if (i < 40u) {
            f = b ^ c ^ d;
            k = 0x6ed9'eba1u;
        } else if (i < 60u) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1b'bcdcu;
        } else {
            f = b ^ c ^ d;
            k = 0xca62'c1d6u;
        }
        uint32_t tmp = __builtin_rotateleft32(a, 5u) + f + e + k + w[i];
        e = d;
        d = c;
        c = __builtin_rotateleft32(b, 30u);
        b = a;
        a = tmp;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

static void sha1_calc(const void *data, uint32_t len, uint8_t out[20])
{
    uint32_t state[5] = {0x6745'2301u, 0xefcd'ab89u, 0x98ba'dcfeu, 0x1032'5476u, 0xc3d2'e1f0u};
    const uint8_t *p = (const uint8_t *)data;
    uint64_t total_bits = (uint64_t)len * 8ull;
    uint32_t pos = 0u;
    bool sent_0x80 = false, done = false;

    while (!done) {
        uint8_t blk[64];
        bool can_fit_len = sent_0x80;
        for (uint32_t i = 0u; i < 64u; i++) {
            if (pos < len) {
                blk[i] = p[pos++];
            } else if (!sent_0x80) {
                blk[i] = 0x80u;
                sent_0x80 = true;
                if (i <= 55u)
                    can_fit_len = true;
            } else {
                blk[i] = 0u;
            }
        }
        if (can_fit_len) {
            for (uint32_t i = 0u; i < 8u; i++)
                blk[56u + i] = (uint8_t)(total_bits >> ((7u - i) * 8u));
            done = true;
        }
        sha1_transform(state, blk);
    }

    for (uint32_t i = 0u; i < 5u; i++) {
        uint32_t be = __builtin_bswap32(state[i]);
        memcpy(out + i * 4u, &be, 4u);
    }
}

#ifndef NUDFU
static void ser_puts(const char *s) { usb_serial_write(s, (s == nullptr) ? 0u : strlen(s)); }
#endif
static void log_err(const char *msg) { printf("\x1b[31merror: %s\x1b[0m\n", msg); }

static void init_usb_serial_id([[maybe_unused]] bool recovery)
{
    uint32_t f0 = mmio_read32(CHIPID_BASE + 0x00u);
    uint32_t lo = mmio_read32(CHIPID_BASE + CHIPID_ECIDLO);
    uint32_t hi = mmio_read32(CHIPID_BASE + CHIPID_ECIDHI);
    uint32_t scratch0 = mmio_read32(PMGR_BASE + PMGR_SCRATCH0);

    uint32_t chip_rev = (((hi >> 13) & 0x7u) << 4) | ((hi >> 10) & 0x7u);
    uint32_t cpfm = f0 & 3u;
    uint32_t scep = (f0 >> 9) & 0x7fu;
    uint32_t board_id = (scratch0 & 1u) ? ((scratch0 >> 16) & 0xffu) : ((f0 >> 4) & 0x3u);
    uint32_t ibfl = ((f0 & 2u) ? (1u << 3) : 0u) | ((f0 & 1u) ? (1u << 4) : 0u);

    uint64_t ecid = ((uint64_t)(lo & ((1u << 21) - 1u)) << 21) |
                    ((uint64_t)((lo >> 21u) & 0x1fu) << 16) |
                    ((uint64_t)((hi >> 2u) & 0xffu) << 8) | ((uint64_t)((lo >> 26u) & 0x3fu) << 2) |
                    (uint64_t)(hi & 0x3u);

#ifndef NUDFU
    char srnm[20] = {};
    uint32_t srnm_got = fs_syscfg_copy('SrNm', srnm, 16u);
    srnm[(srnm_got < 16u) ? srnm_got : 16u] = '\0';
#endif

    const struct {
        uint64_t val;
        const char *tag;
        uint32_t digits;
    } fields[] = {
        {chip_rev, "CPID:8940 CPRV:", 2u},
        {cpfm, " CPFM:", 2u},
        {scep, " SCEP:", 2u},
        {board_id, " BDID:", 2u},
        {ecid, " ECID:", 16u},
        {ibfl, " IBFL:", 2u},
    };

    g_serial_str[0] = '\0';
    for (size_t i = 0u; i < countof(fields); i++) {
        strlcat(g_serial_str, fields[i].tag, (uint32_t)sizeof(g_serial_str));
        append_hex(
            g_serial_str, (uint32_t)sizeof(g_serial_str), fields[i].val, fields[i].digits, true);
    }
#ifdef NUDFU
    strlcat(g_serial_str, " SRTG:[nuloader]", (uint32_t)sizeof(g_serial_str));
#else
    if (!recovery)
        strlcat(g_serial_str, " SRTG:[nuloader]", (uint32_t)sizeof(g_serial_str));
    if (srnm[0] != '\0' && strlen(g_serial_str) + 26u <= 126u) {
        strlcat(g_serial_str, " SRNM:[", (uint32_t)sizeof(g_serial_str));
        strlcat(g_serial_str, srnm, (uint32_t)sizeof(g_serial_str));
        strlcat(g_serial_str, "]", (uint32_t)sizeof(g_serial_str));
    }
#endif

    if ((scratch0 & 2u) == 0u) {
        uint64_t z = timer_ticks() ^ ((uint64_t)lo << 32) ^ (uint64_t)hi ^ 0x9e37'79b9'7f4a'7c15ull;
        z = (z ^ (z >> 30)) * 0xbf58'476d'1ce4'e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d0'49bb'1331'11ebull;
        z ^= z >> 31;
        mmio_write32(PMGR_BASE + PMGR_SCRATCH14, (uint32_t)z);
        mmio_write32(PMGR_BASE + PMGR_SCRATCH15, (uint32_t)(z >> 32));
        mmio_write32(PMGR_BASE + PMGR_SCRATCH0, scratch0 | 2u);
    }

    uint32_t nraw[2] = {mmio_read32(PMGR_BASE + PMGR_SCRATCH14),
                        mmio_read32(PMGR_BASE + PMGR_SCRATCH15)};
    uint8_t nhash[20];
    sha1_calc(nraw, 8u, nhash);

    strlcpy(g_nonce_str, " NONC:", (uint32_t)sizeof(g_nonce_str));
    for (uint32_t i = 0u; i < countof(nhash); i++)
        append_hex(g_nonce_str, (uint32_t)sizeof(g_nonce_str), nhash[i], 2u, true);
}

// Img3 + complzss + raw ARM launch helpers
static bool img3_unwrap_data(uint32_t *in_out_addr, uint32_t *in_out_len, const char **out_err)
{
    const uint8_t *p = (const uint8_t *)(uintptr_t)(*in_out_addr);
    uint32_t len = *in_out_len;
    if (len < 20u || le32(p) != 0x496d'6733u)
        return true;

    uint32_t full_size = le32(p + 4u);
    uint32_t limit = (full_size > 20u && full_size <= len) ? full_size : len;
    uint32_t data_off = 0u, data_len = 0u;
    bool has_kbag = false;

    for (uint32_t off = 20u; off + 12u <= limit;) {
        uint32_t tag = le32(p + off), t_total = le32(p + off + 4u), t_data = le32(p + off + 8u);
        if (t_total < 12u || t_total > limit - off || t_data > t_total - 12u)
            break;
        if (tag == 0x4b42'4147u) {
            has_kbag = true;
        } else if (tag == 0x4441'5441u) {
            data_off = off + 12u;
            data_len = t_data;
        }
        off += t_total;
    }

    if (data_len == 0u) {
        *out_err = "Img3 missing DATA tag";
        return false;
    }
    if (has_kbag) {
        bool plain = false;
        if (data_len >= 0x40u) {
            uint32_t w0 = le32(p + data_off), w1 = le32(p + data_off + 4u);
            plain = (w0 == 0xe59f'f018u && w1 == 0xe59f'f018u) ||
                    (w0 == 0xf10c'01c0u && w1 == 0xe3a0'0000u) || w0 == 0xfeed'faceu ||
                    be32(p + data_off) == 0x636f'6d70u || !memcmp(p + data_off, "iBootIm", 8u);
        }
        if (!plain) {
            *out_err = "encrypted Img3 (KBAG)";
            return false;
        }
    }

    *in_out_addr += data_off;
    *in_out_len = data_len;
    return true;
}

#ifndef NUDFU
static uint32_t calc_adler32(const uint8_t *buf, uint32_t len)
{
    uint32_t s1 = 1u, s2 = 0u;
    for (uint32_t i = 0u; i < len; i++) {
        s1 = (s1 + buf[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

static bool decompress_complzss(const uint8_t *src,
                                uint32_t src_len,
                                uint8_t *dst,
                                uint32_t dst_cap,
                                uint32_t *out_len,
                                const char **out_err)
{
    if (src_len < 0x180u || be32(src) != 0x636f'6d70u || be32(src + 4u) != 0x6c7a'7373u)
        return false;

    uint32_t expected_adler = be32(src + 8u);
    uint32_t uncomp_size = be32(src + 12u);
    uint32_t comp_size = be32(src + 16u);
    if (uncomp_size == 0u || uncomp_size > dst_cap || comp_size > src_len - 0x180u) {
        *out_err = "complzss bounds error";
        return false;
    }

    constexpr uint32_t N = 4096u, F = 18u;
    memset_explicit(g_lzss_win, ' ', N - F);

    uint32_t r = N - F, flags = 0u, out = 0u;
    const uint8_t *sp = src + 0x180u, *sp_end = sp + comp_size;

    while (sp < sp_end && out < uncomp_size) {
        flags >>= 1;
        if ((flags & 0x100u) == 0u) {
            if (sp >= sp_end)
                break;
            flags = (uint32_t)(*sp++) | 0xff00u;
        }
        if (flags & 1u) {
            if (sp >= sp_end)
                break;
            uint8_t c = *sp++;
            dst[out++] = c;
            g_lzss_win[r++] = c;
            r &= N - 1u;
        } else {
            if (sp + 2u > sp_end)
                break;
            uint32_t i = *sp++, j = *sp++;
            uint32_t off = i | ((j & 0xf0u) << 4), cnt = (j & 0x0fu) + 2u;
            for (uint32_t k = 0u; k <= cnt && out < uncomp_size; k++) {
                uint8_t c = g_lzss_win[(off + k) & (N - 1u)];
                dst[out++] = c;
                g_lzss_win[r++] = c;
                r &= N - 1u;
            }
        }
    }

    if (out != uncomp_size) {
        *out_err = "LZSS size mismatch";
        return false;
    }
    if (calc_adler32(dst, out) != expected_adler) {
        *out_err = "LZSS Adler-32 mismatch";
        return false;
    }
    *out_len = out;
    return true;
}
#endif

static bool mem_contains(const uint8_t *buf, uint32_t len, const uint8_t *pat, uint32_t pat_len)
{
    if (pat_len == 0u || len < pat_len)
        return false;
    uint32_t limit = len - pat_len;
    for (uint32_t i = 0u; i <= limit; i++) {
        if (buf[i] == pat[0] && memcmp(buf + i, pat, pat_len) == 0)
            return true;
    }
    return false;
}

static bool is_mostly_byte(const uint8_t *buf, uint32_t len, uint8_t val)
{
    if (len == 0u)
        return false;
    uint32_t hits = 0u;
    for (uint32_t i = 0u; i < len; i++) {
        if (buf[i] == val)
            hits++;
    }
    return (uint64_t)hits * 10ull >= (uint64_t)len * 9ull;
}

static bool is_legit_img_hdr(const uint8_t *buf, uint32_t len)
{
    if (len < 4u)
        return false;
    uint32_t w0 = le32(buf);
    return w0 == 0x496d'6733u || w0 == 0xe59f'f018u;
}

static bool has_checkm8_sig(const uint8_t *buf, uint32_t len)
{
    static constexpr uint8_t SIG_TAG[] = {'D', ':', '[', 'c', 'h', 'e', 'c', 'k', 'm', '8', ']'};
    static constexpr uint8_t SIG_CMDS[] = {
        'c', 'e', 'x', 'e', 'e', 'n', 'o', 'd', 'c', 'm', 'e', 'm'};
    static constexpr uint8_t SIG_PROLOG[] = {
        0x00u, 0x40u, 0xa0u, 0xe3u, 0xf0u, 0x40u, 0x2du, 0xe9u};

    return mem_contains(buf, len, SIG_TAG, (uint32_t)sizeof(SIG_TAG)) ||
           mem_contains(buf, len, SIG_CMDS, (uint32_t)sizeof(SIG_CMDS)) ||
           (g_cm8.spray_hits >= 4u && mem_contains(buf, len, SIG_PROLOG, (uint32_t)sizeof(SIG_PROLOG)));
}

static bool is_checkm8_payload(const uint8_t *buf, uint32_t len)
{
    if (buf == nullptr || len == 0u || is_legit_img_hdr(buf, len))
        return false;
    if (len >= 32u && is_mostly_byte(buf, len, 0xccu))
        return true;
    if (len <= 4096u && has_checkm8_sig(buf, len))
        return true;
    return false;
}

static void report_checkm8()
{
    g_cm8.blocked = true;
    g_ctx.dfu_done = false;
    if (!g_cm8.reported) {
        g_cm8.reported = true;
        log_err("too low elo to checkm8 nuloader");
    }
}

static bool prepare_raw_payload(uint32_t src,
                                uint32_t len,
                                exec_params_t *out_params,
                                uint32_t *out_tramp,
                                const char **out_err)
{
    if (len == 0u) {
        *out_err = "empty payload";
        return false;
    }
    const uint8_t *p = (const uint8_t *)(uintptr_t)src;
    if (len >= 16u && p[len - 8u] == 'U' && p[len - 7u] == 'F' && p[len - 6u] == 'D' &&
        p[len - 5u] == 16u) {
        len -= 16u;
        if (len == 0u) {
            *out_err = "empty payload after DFU suffix";
            return false;
        }
    }
    if (is_checkm8_payload(p, len)) {
        report_checkm8();
        *out_err = nullptr;
        return false;
    }
    if (!img3_unwrap_data(&src, &len, out_err))
        return false;

    p = (const uint8_t *)(uintptr_t)src;
    uint32_t dst = src, entry = src;
    if (len >= 0x40u && le32(p) == 0xe59f'f018u) {
        uint32_t vec0 = le32(p + 0x20u);
        if (vec0 >= SRAM_BASE_ADDR && vec0 < SRAM_BASE_ADDR + SRAM_MAX_SIZE && len <= SRAM_MAX_SIZE)
            dst = entry = SRAM_BASE_ADDR;
        else if (vec0 >= IBEC_BASE_ADDR && vec0 < IBEC_BASE_ADDR + IBEC_MAX_SIZE &&
                 len <= IBEC_MAX_SIZE)
            dst = entry = IBEC_BASE_ADDR;
    }
    if ((entry & 3u) != 0u) {
        *out_err = "unaligned payload entry";
        return false;
    }

    if (!exec_pick_trampoline(dst, len, src, len, out_tramp)) {
        *out_err = "no safe trampoline page in DRAM";
        return false;
    }

    *out_params = (exec_params_t){
        .dst = dst,
        .src = src,
        .len = len,
        .entry = entry,
        .flags = EXEC_FLAG_DISABLE_CACHES,
    };
    return true;
}

#ifndef NUDFU
static bool pick_region(uint32_t size,
                        const uint32_t avoid[][2],
                        uint32_t avoid_cnt,
                        uint32_t min_addr,
                        uint32_t *out_addr)
{
    uint32_t self_s = (uint32_t)exec_self_start();
    uint32_t self_sz = (uint32_t)(exec_self_end() - exec_self_start());

    for (uint32_t addr = min_addr; (uint64_t)addr + size <= DRAM_END; addr += 0x0010'0000u) {
        if (!exec_in_dram(addr, size) || exec_ranges_overlap(addr, size, self_s, self_sz) ||
            exec_ranges_overlap(addr, size, (uint32_t)VRAM_BASE, RESERVED_TOP_SIZE)) {
            continue;
        }
        bool clash = false;
        for (uint32_t i = 0u; i < avoid_cnt; i++) {
            if (exec_ranges_overlap(addr, size, avoid[i][0], avoid[i][1])) {
                clash = true;
                break;
            }
        }
        if (!clash) {
            *out_addr = addr;
            return true;
        }
    }
    return false;
}
#endif

// DFU callbacks
static void dfu_cb_reset_state(bool abort, [[maybe_unused]] void *ctx)
{
    g_ctx.total_rx = 0u;
    g_ctx.dfu_rx_started = false;
    if (g_cm8.blocked) {
        g_ctx.dfu_status = DFU_ERR_STALLEDPKT;
        g_ctx.dfu_state = DFU_ST_ERROR;
        return;
    }
    g_ctx.dfu_status = DFU_ERR_OK;
    g_ctx.dfu_state = DFU_ST_IDLE;
    puts(abort ? "dfu: abort" : "dfu: clear status");
}

static void dfu_cb_dnload_start(uint32_t len,
                                bool *ok,
                                uint8_t *err_code,
                                [[maybe_unused]] void *ctx)
{
    if (g_cm8.blocked) {
        g_ctx.dfu_status = *err_code = DFU_ERR_STALLEDPKT;
        g_ctx.dfu_state = DFU_ST_ERROR;
        *ok = false;
        return;
    }
    if (len > DFU_XFER_SIZE) {
        g_ctx.dfu_status = *err_code = DFU_ERR_STALLEDPKT;
        g_ctx.dfu_state = DFU_ST_ERROR;
        *ok = false;
        log_err("dfu packet > 2048 bytes");
        return;
    }
    if (len > g_ctx.rx_cap || g_ctx.total_rx > g_ctx.rx_cap - len) {
        g_ctx.dfu_status = *err_code = DFU_ERR_ADDRESS;
        g_ctx.dfu_state = DFU_ST_ERROR;
        *ok = false;
        log_err("dfu buffer overflow");
        return;
    }
    if (!g_ctx.dfu_rx_started) {
        g_ctx.dfu_rx_started = true;
        puts("dfu: receiving...");
    }
    *ok = true;
    *err_code = DFU_ERR_OK;
}

static void dfu_cb_dnload_chunk(const uint8_t *data,
                                uint32_t len,
                                bool *ok,
                                uint8_t *err_code,
                                [[maybe_unused]] void *ctx)
{
    if (g_ctx.total_rx == 0u && is_checkm8_payload(data, len))
        report_checkm8();
    if (g_cm8.blocked) {
        g_ctx.dfu_status = *err_code = DFU_ERR_STALLEDPKT;
        g_ctx.dfu_state = DFU_ST_ERROR;
        *ok = false;
        return;
    }
    if (len > g_ctx.rx_cap || g_ctx.total_rx > g_ctx.rx_cap - len) {
        g_ctx.dfu_status = *err_code = DFU_ERR_ADDRESS;
        g_ctx.dfu_state = DFU_ST_ERROR;
        *ok = false;
        return;
    }
    memcpy((void *)(uintptr_t)(g_ctx.rx_base + g_ctx.total_rx), data, len);
    g_ctx.total_rx += len;
    g_ctx.dfu_status = *err_code = DFU_ERR_OK;
    g_ctx.dfu_state = DFU_ST_DNLOAD_IDLE;
    *ok = true;
}

static bool dfu_cb_string_req(uint8_t idx,
                              uint16_t lang_id,
                              uint16_t w_len,
                              const char **override_str,
                              [[maybe_unused]] void *ctx)
{
    /* checkm8 A5 heap spray sends repeated DT_STRING requests with wIndex=0x040a,
     * wLen=0x80/0x81/0xc0/0xc1 */
    if (lang_id == 0x040au &&
        (w_len == 0x0080u || w_len == 0x0081u || w_len == 0x00c0u || w_len == 0x00c1u)) {
        if (g_cm8.spray_hits < 0xffffu)
            g_cm8.spray_hits++;
        if (g_cm8.spray_hits >= 8u)
            report_checkm8();
    }
    if (g_cm8.blocked) {
        if (lang_id == 0x040au)
            return false;
        if (idx == 4u && override_str != nullptr)
            *override_str = "error: too low elo";
    }
    return true;
}

static void dfu_cb_partial_abort(const uint8_t *data,
                                 uint32_t got,
                                 uint32_t expected,
                                 [[maybe_unused]] void *ctx)
{
    if (got >= 16u && is_mostly_byte(data, got, 0xccu)) {
        report_checkm8();
        return;
    }
    if (has_checkm8_sig(data, got)) {
        report_checkm8();
        return;
    }
    if (g_cm8.spray_hits >= 4u && got >= 16u && got < expected) {
        report_checkm8();
    }
}

static bool dfu_cb_eof([[maybe_unused]] void *ctx)
{
    if (g_cm8.blocked) {
        g_ctx.dfu_status = DFU_ERR_STALLEDPKT;
        g_ctx.dfu_state = DFU_ST_ERROR;
        return false;
    }
    g_ctx.dfu_status = DFU_ERR_OK;
    g_ctx.dfu_state = DFU_ST_MANIFEST_SYNC;
    printf("\x1b[32mdfu: received %u bytes\x1b[0m\n", g_ctx.total_rx);
    return true;
}

static uint8_t dfu_cb_getstatus(uint32_t *poll_ms, uint8_t *out_status, [[maybe_unused]] void *ctx)
{
    *poll_ms = 1u;
    if (g_ctx.dfu_state == DFU_ST_MANIFEST_SYNC) {
        g_ctx.dfu_state = DFU_ST_MANIFEST;
        *poll_ms = 20u;
    } else if (g_ctx.dfu_state == DFU_ST_MANIFEST) {
        g_ctx.dfu_state = DFU_ST_MANIFEST_WAIT_RESET;
        *poll_ms = 20u;
        puts("dfu: waiting for usb reset");
    }
    *out_status = g_ctx.dfu_status;
    return (uint8_t)g_ctx.dfu_state;
}

static uint8_t dfu_cb_getstate([[maybe_unused]] void *ctx) { return (uint8_t)g_ctx.dfu_state; }

static void dfu_cb_bus_reset([[maybe_unused]] void *ctx)
{
    if (!g_cm8.blocked && g_ctx.dfu_state == DFU_ST_MANIFEST_WAIT_RESET && g_ctx.total_rx > 0u)
        g_ctx.dfu_done = true;
    else
        puts("usb: bus reset");
}

static void common_cb_event(const char *msg, [[maybe_unused]] void *ctx) { printf("%s\n", msg); }

#ifndef NUDFU
// Recovery environment & commands
static env_slot_t *env_find(const char *name)
{
    for (uint32_t i = 0u; i < countof(g_env); i++)
        if (g_env[i].used && eq_ci(g_env[i].name, name))
            return &g_env[i];
    return nullptr;
}

static const char *rec_env_get(const char *name)
{
    env_slot_t *s = env_find(name);
    return (s != nullptr) ? s->val : nullptr;
}

static bool rec_env_set(const char *name, const char *val)
{
    env_slot_t *s = env_find(name);
    if (s == nullptr) {
        for (uint32_t i = 0u; i < countof(g_env); i++) {
            if (!g_env[i].used) {
                s = &g_env[i];
                s->used = true;
                strlcpy(s->name, name, ENV_NAME_LEN);
                break;
            }
        }
    }
    if (s == nullptr)
        return false;
    const char *src = (val != nullptr) ? val : "";
    if (src < s->val || src >= s->val + ENV_VAL_LEN) {
        strlcpy(s->val, src, ENV_VAL_LEN);
    } else if (src != s->val) {
        size_t n = strnlen(src, ENV_VAL_LEN - 1u);
        memmove(s->val, src, n);
        s->val[n] = '\0';
    }
    return true;
}

static void rec_env_set_hex(const char *name, uint32_t val)
{
    char buf[16] = "0x";
    uint32_t digits = 1u;
    for (uint32_t t = val >> 4; t != 0u; t >>= 4)
        digits++;
    append_hex(buf, (uint32_t)sizeof(buf), val, digits, false);
    rec_env_set(name, buf);
}

static void rec_env_unset(const char *name)
{
    env_slot_t *s = env_find(name);
    if (s != nullptr) {
        s->used = false;
        s->name[0] = s->val[0] = '\0';
    }
}

static void rec_env_init_defaults()
{
    static const struct {
        const char *k;
        const char *v;
    } DEFAULTS[] = {
        {"boot-args", ""},
        {"auto-boot", "true"},
        {"bootdelay", "0"},
        {"build-style", "RELEASE"},
        {"build-version", "nuloader"},
        {"config_board", "k94ap"},
        {"secure-boot", "1"},
        {"image-version", "3"},
        {"boot-partition", "0"},
        {"boot-path", "/boot/mach_kernel"},
        {"boot-command", "fsboot"},
    };

    memset_explicit(g_env, 0, (uint32_t)sizeof(g_env));
    rec_env_set_hex("loadaddr", g_ctx.rx_base);
    rec_env_set_hex("filesize", 0u);
    rec_env_set_hex("ramdisk-size", g_ctx.rx_cap);
    for (size_t i = 0u; i < countof(DEFAULTS); i++)
        rec_env_set(DEFAULTS[i].k, DEFAULTS[i].v);
}

static uint32_t rec_env_u32(const char *name, uint32_t def)
{
    const char *v = rec_env_get(name);
    uint32_t out = def;
    return (v != nullptr && parse_u32(v, &out)) ? out : def;
}

static void rec_out_err(bool serial_out, const char *s)
{
    if (serial_out) {
        ser_puts(s);
        ser_puts("\r\n");
    }
    log_err(s);
}

static bool rec_load_kernel_and_schedule(uint32_t addr,
                                         uint32_t len,
                                         bool serial_out,
                                         const char *tag)
{
    const char *err = nullptr;
    if (!img3_unwrap_data(&addr, &len, &err)) {
        rec_out_err(serial_out, (err != nullptr) ? err : "Img3 error");
        return false;
    }

    const uint8_t *kp = (const uint8_t *)(uintptr_t)addr;
    if (len >= 0x180u && be32(kp) == 0x636f'6d70u && be32(kp + 4u) == 0x6c7a'7373u) {
        uint32_t uncomp_len = 0u;
        if (!decompress_complzss(
                kp, len, (uint8_t *)(uintptr_t)g_ctx.work_buf, g_ctx.work_cap, &uncomp_len, &err)) {
            rec_out_err(serial_out, (err != nullptr) ? err : "LZSS decompress failed");
            return false;
        }
        addr = g_ctx.work_buf;
        len = uncomp_len;
    }

    if (!macho_load_mem((const void *)(uintptr_t)addr, len, 0x8000'0000u, &g_pending_img, &err)) {
        rec_out_err(serial_out, (err != nullptr) ? err : "invalid Mach-O");
        return false;
    }

    if (g_ctx.dt_size == 0u) {
        if (!io_fs_ready()) {
            rec_out_err(serial_out, "no DeviceTree loaded");
            return false;
        }
        uint64_t sz64 = 0ull;
        uint32_t got = 0u;
        if (!io_fs_file_size("/boot/DeviceTree.bin", &sz64) || sz64 == 0ull ||
            sz64 > g_ctx.dt_cap ||
            !io_fs_read_file(
                "/boot/DeviceTree.bin", (void *)(uintptr_t)g_ctx.dt_buf, g_ctx.dt_cap, &got) ||
            got == 0u) {
            rec_out_err(serial_out, "DeviceTree not loaded");
            return false;
        }
        g_ctx.dt_size = got;
    }

    g_ctx.pending_bootx = true;
    printf("\x1b[32m%s: entry 0x%08x\x1b[0m\n", tag, g_pending_img.entry_phys);
    if (serial_out)
        ser_puts("booting kernel...\r\n");
    return true;
}

static bool rec_cmd_ticket(bool serial_out)
{
    uint32_t addr = rec_env_u32("loadaddr", g_ctx.rx_base);
    uint32_t len = rec_env_u32("filesize", 0u);
    if (len < 4u || len > 8192u || !exec_in_dram(addr, len)) {
        rec_out_err(serial_out, "ticket: invalid filesize");
        return false;
    }

    const uint8_t *p = (const uint8_t *)(uintptr_t)addr;
    if (p[0] != 0x30u) {
        rec_out_err(serial_out, "ticket: malformed DER");
        return false;
    }

    uint32_t der_len = 0u;
    if ((p[1] & 0x80u) == 0u) {
        der_len = 2u + (uint32_t)p[1];
    } else {
        uint32_t n = (uint32_t)(p[1] & 0x7fu);
        if (n == 0u || n > 3u || 2u + n > len) {
            rec_out_err(serial_out, "ticket: malformed DER length");
            return false;
        }
        uint32_t clen = 0u;
        for (uint32_t i = 0u; i < n; i++)
            clen = (clen << 8) | (uint32_t)p[2u + i];
        der_len = 2u + n + clen;
    }

    if (der_len == 0u || der_len > len) {
        rec_out_err(serial_out, "ticket: truncated DER");
        return false;
    }

    sha1_calc(p, der_len, g_ctx.ticket_hash);
    g_ctx.has_ticket_hash = true;
    g_ctx.ticket_size = der_len;
    printf("ticket: %u bytes\n", der_len);
    return true;
}

static bool rec_load_stage_buf(uint32_t argc,
                               char *const argv[],
                               bool serial_out,
                               bool is_dt,
                               uint32_t dst_buf,
                               uint32_t dst_cap,
                               uint32_t *out_len)
{
    uint32_t addr = rec_env_u32("loadaddr", g_ctx.rx_base);
    uint32_t len = rec_env_u32("filesize", 0u);
    if (argc == 2u) {
        uint32_t v = 0u;
        if (!parse_u32(argv[1], &v)) {
            rec_out_err(serial_out,
                        is_dt ? "devicetree: invalid argument" : "ramdisk: invalid argument");
            return false;
        }
        if (v >= 0x8000'0000u)
            addr = v;
        else
            len = v;
    } else if (argc >= 3u) {
        if (!parse_u32(argv[1], &addr) || !parse_u32(argv[2], &len)) {
            rec_out_err(serial_out,
                        is_dt ? "devicetree: invalid arguments" : "ramdisk: invalid arguments");
            return false;
        }
    }

    if (len == 0u || !exec_in_dram(addr, len)) {
        rec_out_err(serial_out,
                    is_dt ? "devicetree: invalid address/filesize"
                          : "ramdisk: invalid address/filesize");
        return false;
    }

    const char *err = nullptr;
    if (!img3_unwrap_data(&addr, &len, &err)) {
        rec_out_err(serial_out,
                    (err != nullptr) ? err
                                     : (is_dt ? "devicetree: Img3 error" : "ramdisk: Img3 error"));
        return false;
    }
    if (len > dst_cap) {
        rec_out_err(serial_out, is_dt ? "devicetree: image too large" : "ramdisk: image too large");
        return false;
    }

    memmove((void *)(uintptr_t)dst_buf, (const void *)(uintptr_t)addr, len);
    *out_len = len;
    return true;
}

static bool rec_cmd_devicetree(uint32_t argc, char *const argv[], bool serial_out)
{
    uint32_t len = 0u;
    if (!rec_load_stage_buf(argc, argv, serial_out, true, g_ctx.dt_buf, g_ctx.dt_cap, &len))
        return false;

    dt_tree_t dt;
    if (!dt_init(&dt, (void *)(uintptr_t)g_ctx.dt_buf, len, g_ctx.dt_cap)) {
        rec_out_err(serial_out, "devicetree: invalid binary");
        return false;
    }

    g_ctx.dt_size = len;
    printf("devicetree: %u bytes\n", len);
    if (serial_out)
        ser_puts("loaded device tree\r\n");
    return true;
}

static bool rec_cmd_ramdisk(uint32_t argc, char *const argv[], bool serial_out)
{
    uint32_t len = 0u;
    if (!rec_load_stage_buf(argc, argv, serial_out, false, g_ctx.rd_buf, g_ctx.rd_cap, &len))
        return false;

    g_ctx.rd_size = len;
    printf("ramdisk: %u bytes\n", len);
    if (serial_out)
        ser_puts("loaded ramdisk\r\n");
    return true;
}

static bool rec_cmd_bootx(uint32_t argc, char *const argv[], bool serial_out)
{
    uint32_t addr = rec_env_u32("loadaddr", g_ctx.rx_base);
    uint32_t len = rec_env_u32("filesize", 0u);
    if (argc >= 2u && !parse_u32(argv[1], &addr)) {
        rec_out_err(serial_out, "bootx: invalid address");
        return false;
    }
    if (len == 0u || !exec_in_dram(addr, len)) {
        rec_out_err(serial_out, "bootx: invalid address/filesize");
        return false;
    }
    return rec_load_kernel_and_schedule(addr, len, serial_out, "bootx");
}

static bool rec_cmd_memboot(uint32_t argc, char *const argv[], bool serial_out)
{
    uint32_t addr = rec_env_u32("loadaddr", g_ctx.rx_base);
    uint32_t len = rec_env_u32("filesize", 0u);
    if (argc == 2u) {
        uint32_t v = 0u;
        if (!parse_u32(argv[1], &v)) {
            rec_out_err(serial_out, "memboot: invalid argument");
            return false;
        }
        if (v >= 0x8000'0000u)
            addr = v;
        else
            len = v;
    } else if (argc >= 3u) {
        if (!parse_u32(argv[1], &addr) || !parse_u32(argv[2], &len)) {
            rec_out_err(serial_out, "memboot: invalid arguments");
            return false;
        }
    }
    if (len == 0u || !exec_in_dram(addr, len)) {
        rec_out_err(serial_out, "memboot: invalid address/filesize");
        return false;
    }

    uint32_t k_addr = 0u, k_len = 0u;
    const uint8_t *base = (const uint8_t *)(uintptr_t)addr;

    for (uint32_t off = 0u; off + 20u <= len && le32(base + off) == 0x496d'6733u;) {
        uint32_t skip = le32(base + off + 4u);
        uint32_t buf_len = le32(base + off + 8u);
        uint32_t itype = le32(base + off + 16u);
        if (buf_len > len - off - 20u)
            break;

        uint32_t sub_addr = addr + off, sub_len = 20u + buf_len;
        const char *err = nullptr;
        if (itype == 'dtre') {
            if (!img3_unwrap_data(&sub_addr, &sub_len, &err) || sub_len > g_ctx.dt_cap) {
                rec_out_err(serial_out, (err != nullptr) ? err : "memboot: bad devicetree");
                return false;
            }
            memmove((void *)(uintptr_t)g_ctx.dt_buf, (const void *)(uintptr_t)sub_addr, sub_len);
            dt_tree_t dt;
            if (!dt_init(&dt, (void *)(uintptr_t)g_ctx.dt_buf, sub_len, g_ctx.dt_cap)) {
                rec_out_err(serial_out, "memboot: invalid devicetree");
                return false;
            }
            g_ctx.dt_size = sub_len;
        } else if (itype == 'rdsk') {
            if (!img3_unwrap_data(&sub_addr, &sub_len, &err) || sub_len > g_ctx.rd_cap) {
                rec_out_err(serial_out, (err != nullptr) ? err : "memboot: bad ramdisk");
                return false;
            }
            memmove((void *)(uintptr_t)g_ctx.rd_buf, (const void *)(uintptr_t)sub_addr, sub_len);
            g_ctx.rd_size = sub_len;
        } else if (itype == 'krnl' || itype == 'rkrn') {
            k_addr = sub_addr;
            k_len = sub_len;
        }

        if (skip == 0u || skip > len - off)
            break;
        off += skip;
    }

    if (k_addr == 0u || k_len == 0u) {
        rec_out_err(serial_out, "memboot: kernelcache not found");
        return false;
    }
    return rec_load_kernel_and_schedule(k_addr, k_len, serial_out, "memboot");
}

static bool rec_cmd_go(uint32_t argc, char *const argv[], bool serial_out)
{
    uint32_t addr = rec_env_u32("loadaddr", g_ctx.rx_base);
    uint32_t len = rec_env_u32("filesize", 0u);
    if (argc >= 2u && !parse_u32(argv[1], &addr)) {
        rec_out_err(serial_out, "go: invalid address");
        return false;
    }
    if (len == 0u || !exec_in_dram(addr, len)) {
        rec_out_err(serial_out, "go: invalid address/filesize");
        return false;
    }

    exec_params_t tmp = {};
    uint32_t tramp = 0u;
    const char *err = nullptr;
    if (!prepare_raw_payload(addr, len, &tmp, &tramp, &err)) {
        rec_out_err(serial_out, (err != nullptr) ? err : "go: invalid image");
        return false;
    }

    g_ctx.pending_addr = addr;
    g_ctx.pending_len = len;
    g_ctx.pending_go = true;
    printf("\x1b[32mgo: 0x%08x\x1b[0m\n", tmp.entry);
    if (serial_out)
        ser_puts("jumping to image...\r\n");
    return true;
}

typedef struct {
    const uint8_t *ptr;
    uint32_t off;
    uint32_t len;
} mem_read_ctx_t;

static bool rec_mem_read(void *ctx, void *buf, uint32_t len, uint32_t *out_read)
{
    auto *m = (mem_read_ctx_t *)ctx;
    uint32_t rem = (m->off < m->len) ? (m->len - m->off) : 0u;
    uint32_t take = (len < rem) ? len : rem;
    if (take > 0u) {
        memcpy(buf, m->ptr + m->off, take);
        m->off += take;
    }
    *out_read = take;
    return take > 0u;
}

static bool rec_draw_mem_picture(uint32_t addr, uint32_t len, uint32_t bg)
{
    mem_read_ctx_t mr = {
        .ptr = (const uint8_t *)(uintptr_t)addr,
        .len = len,
    };
    return display_draw_splash(rec_mem_read, &mr, len, bg, 90);
}

static bool rec_cmd_bgcolor(uint32_t argc, char *const argv[], bool serial_out)
{
    uint32_t r = 0u, g = 0u, b = 0u;
    if (argc != 4u || !parse_u32(argv[1], &r) || !parse_u32(argv[2], &g) ||
        !parse_u32(argv[3], &b) || r > 255u || g > 255u || b > 255u) {
        rec_out_err(serial_out, "bgcolor: expected <r> <g> <b> (0..255)");
        return false;
    }

    g_rec_bg = 0xff00'0000u | (r << 16) | (g << 8) | b;
    if (g_rec_pic_len > 0u && rec_draw_mem_picture(g_rec_pic_buf, g_rec_pic_len, g_rec_bg))
        return true;

    g_rec_pic_len = 0u;
    display_clear(g_rec_bg);
    return true;
}

static bool rec_cmd_setpicture(uint32_t argc, char *const argv[], bool serial_out)
{
    uint32_t addr = rec_env_u32("loadaddr", g_ctx.rx_base);
    uint32_t len = rec_env_u32("filesize", 0u);
    uint32_t opt = 0u;

    if (argc >= 2u && !parse_u32(argv[1], &opt)) {
        rec_out_err(serial_out, "setpicture: invalid optbitmask");
        return false;
    }
    if (argc >= 3u && !parse_u32(argv[2], &addr)) {
        rec_out_err(serial_out, "setpicture: invalid address");
        return false;
    }
    if (argc >= 4u && !parse_u32(argv[3], &len)) {
        rec_out_err(serial_out, "setpicture: invalid size");
        return false;
    }

    if (len == 0u || len > REC_PIC_MAX_SIZE || !exec_in_dram(addr, len)) {
        rec_out_err(serial_out,
                    (len > REC_PIC_MAX_SIZE) ? "setpicture: picture too large"
                                             : "setpicture: invalid address/filesize");
        return false;
    }

    const char *err = nullptr;
    if (!img3_unwrap_data(&addr, &len, &err)) {
        rec_out_err(serial_out, (err != nullptr) ? err : "setpicture: Img3 error");
        return false;
    }
    if (len < 64u || memcmp((const void *)(uintptr_t)addr, "iBootIm", 8u) != 0) {
        rec_out_err(serial_out, "setpicture: invalid iBootIm");
        return false;
    }

    memmove((void *)(uintptr_t)g_rec_pic_buf, (const void *)(uintptr_t)addr, len);
    g_rec_pic_len = len;

    if ((opt & 1u) != 0u && !rec_draw_mem_picture(g_rec_pic_buf, g_rec_pic_len, g_rec_bg)) {
        g_rec_pic_len = 0u;
        rec_out_err(serial_out, "setpicture: invalid iBootIm");
        return false;
    }
    return true;
}

static bool rec_exec_single(char *line, bool serial_out)
{
    char *argv[16];
    uint32_t argc = 0u;
    for (char *p = line; *p != '\0' && argc < countof(argv);) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0' || *p == '#')
            break;
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p != '\0' && *p != '"')
                p++;
            if (*p == '"')
                *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t')
                p++;
            if (*p != '\0')
                *p++ = '\0';
        }
    }
    if (argc == 0u)
        return true;

    printf("\x1b[90m>\x1b[0m");
    for (uint32_t i = 0u; i < argc; i++)
        printf(" %s", argv[i]);
    putc('\n');

    const char *cmd = argv[0];
    if (eq_ci(cmd, "getenv")) {
        if (argc != 2u || eq_ci(argv[1], "com.apple.System.boot-nonce"))
            return false;
        const char *v = rec_env_get(argv[1]);
        if (v == nullptr)
            return false;
        rec_env_set("cmd-results", v);
        if (serial_out) {
            ser_puts(v);
            ser_puts("\r\n");
        }
        return true;
    }
    if (eq_ci(cmd, "setenv")) {
        if (argc < 2u)
            return false;
        if (argc == 2u) {
            rec_env_unset(argv[1]);
        } else {
            char val[ENV_VAL_LEN] = {};
            for (uint32_t i = 2u; i < argc; i++) {
                if (i > 2u)
                    strlcat(val, " ", (uint32_t)sizeof(val));
                strlcat(val, argv[i], (uint32_t)sizeof(val));
            }
            if (!rec_env_set(argv[1], val)) {
                rec_out_err(serial_out, "setenv: environment full");
                return false;
            }
        }
        return true;
    }
    if (eq_ci(cmd, "printenv")) {
        if (argc >= 2u) {
            const char *v = rec_env_get(argv[1]);
            if (v == nullptr) {
                if (serial_out)
                    ser_puts("not set\r\n");
                return false;
            }
            if (serial_out) {
                ser_puts(argv[1]);
                ser_puts(" = \"");
                ser_puts(v);
                ser_puts("\"\r\n");
            }
            return true;
        }
        if (serial_out) {
            for (uint32_t i = 0u; i < countof(g_env); i++) {
                if (g_env[i].used && !eq_ci(g_env[i].name, "cmd-results")) {
                    ser_puts("  ");
                    ser_puts(g_env[i].name);
                    ser_puts(" = \"");
                    ser_puts(g_env[i].val);
                    ser_puts("\"\r\n");
                }
            }
        }
        return true;
    }
    if (eq_ci(cmd, "saveenv"))
        return true;
    if (eq_ci(cmd, "bgcolor"))
        return rec_cmd_bgcolor(argc, argv, serial_out);
    if (eq_ci(cmd, "setpicture"))
        return rec_cmd_setpicture(argc, argv, serial_out);
    if (eq_ci(cmd, "clearenv")) {
        if (argc >= 2u && eq_ci(argv[1], "1")) {
            rec_env_init_defaults();
            return true;
        }
        return false;
    }
    if (eq_ci(cmd, "ticket"))
        return rec_cmd_ticket(serial_out);
    if (eq_ci(cmd, "devicetree"))
        return rec_cmd_devicetree(argc, argv, serial_out);
    if (eq_ci(cmd, "ramdisk"))
        return rec_cmd_ramdisk(argc, argv, serial_out);
    if (eq_ci(cmd, "bootx"))
        return rec_cmd_bootx(argc, argv, serial_out);
    if (eq_ci(cmd, "memboot"))
        return rec_cmd_memboot(argc, argv, serial_out);
    if (eq_ci(cmd, "go"))
        return rec_cmd_go(argc, argv, serial_out);
    if (eq_ci(cmd, "fsboot")) {
        if (!io_fs_ready()) {
            rec_out_err(serial_out, "fsboot: filesystem not mounted");
            return false;
        }
        g_ctx.pending_fsboot = true;
        return true;
    }
    if (eq_ci(cmd, "reboot") || eq_ci(cmd, "reset")) {
        g_ctx.pending_reboot = true;
        if (serial_out)
            ser_puts("rebooting...\r\n");
        return true;
    }
    if (eq_ci(cmd, "echo")) {
        if (serial_out) {
            for (uint32_t i = 1u; i < argc; i++) {
                if (i > 1u)
                    ser_puts(" ");
                ser_puts(argv[i]);
            }
            ser_puts("\r\n");
        }
        return true;
    }
    if (eq_ci(cmd, "help")) {
        if (serial_out)
            ser_puts(
                "commands: getenv setenv printenv saveenv clearenv ticket devicetree "
                "ramdisk bootx memboot go fsboot reboot reset bgcolor setpicture md echo help\r\n");
        return true;
    }
    if (eq_ci(cmd, "md") && argc >= 2u) {
        uint32_t addr = 0u, cnt = 64u;
        if (!parse_u32(argv[1], &addr) || (argc >= 3u && !parse_u32(argv[2], &cnt)))
            return false;
        if (cnt > 256u)
            cnt = 256u;
        if (!exec_in_dram(addr, cnt))
            return false;
        if (serial_out) {
            const uint8_t *mp = (const uint8_t *)(uintptr_t)addr;
            for (uint32_t off = 0u; off < cnt; off += 16u) {
                char row[80] = {};
                append_hex(row, (uint32_t)sizeof(row), addr + off, 8u, false);
                strlcat(row, ": ", (uint32_t)sizeof(row));
                for (uint32_t i = 0u; i < 16u && off + i < cnt; i++) {
                    append_hex(row, (uint32_t)sizeof(row), mp[off + i], 2u, false);
                    strlcat(row, " ", (uint32_t)sizeof(row));
                }
                strlcat(row, "\r\n", (uint32_t)sizeof(row));
                ser_puts(row);
            }
        }
        return true;
    }

    if (serial_out)
        ser_puts("?SYNTAX ERROR\r\n");
    return false;
}

static bool rec_exec_line(const char *raw, bool serial_out)
{
    char buf[513];
    strlcpy(buf, raw, (uint32_t)sizeof(buf));

    bool ok = true;
    for (char *cur = buf; cur != nullptr && *cur != '\0';) {
        char *semi = cur;
        bool in_quote = false;
        while (*semi != '\0' && (in_quote || *semi != ';')) {
            if (*semi == '"')
                in_quote = !in_quote;
            semi++;
        }
        if (*semi == ';')
            *semi++ = '\0';
        else
            semi = nullptr;
        if (!rec_exec_single(cur, serial_out))
            ok = false;
        cur = semi;
    }
    return ok;
}

// Recovery USB callbacks
static bool rec_cb_vendor_cmd([[maybe_unused]] uint16_t cmd_id,
                              const char *cmd,
                              [[maybe_unused]] bool blind,
                              [[maybe_unused]] void *ctx)
{
    return rec_exec_line(cmd, false);
}

static const char *rec_cb_get_cmd_result([[maybe_unused]] uint16_t cmd_id,
                                         [[maybe_unused]] void *ctx)
{
    return rec_env_get("cmd-results");
}

static void rec_cb_bulk_rx_start([[maybe_unused]] void *ctx, uint32_t *out_addr, uint32_t *out_cap)
{
    uint32_t addr = rec_env_u32("loadaddr", g_ctx.rx_base);
    if ((addr & 63u) != 0u || !exec_in_dram(addr, 4096u) || addr < g_ctx.rx_base ||
        addr >= g_ctx.rx_base + g_ctx.rx_cap || (g_ctx.rx_base + g_ctx.rx_cap) - addr < 512u) {
        addr = g_ctx.rx_base;
        rec_env_set_hex("loadaddr", addr);
    }

    g_ctx.total_rx = 0u;
    rec_env_set_hex("filesize", 0u);
    puts("rx: receiving...");

    *out_addr = addr;
    *out_cap = ((g_ctx.rx_base + g_ctx.rx_cap) - addr) & ~511u;
}

static void rec_cb_bulk_rx_done(uint32_t bytes, bool err_pkt, [[maybe_unused]] void *ctx)
{
    g_ctx.total_rx = err_pkt ? 0u : bytes;
    rec_env_set_hex("filesize", g_ctx.total_rx);
    if (err_pkt)
        log_err("rx error packet");
    else
        printf("\x1b[32mrx: %u bytes\x1b[0m\n", bytes);
}

static void rec_cb_serial_state([[maybe_unused]] bool active, [[maybe_unused]] void *ctx)
{
    g_ctx.ser_len = 0u;
    g_ser_ignore_lf = false;
}

static void rec_cb_serial_rx(const uint8_t *data, uint32_t len, [[maybe_unused]] void *ctx)
{
    for (uint32_t i = 0u; i < len; i++) {
        uint8_t c = data[i];
        bool was_ignore_lf = g_ser_ignore_lf;
        g_ser_ignore_lf = false;
        if (was_ignore_lf && c == '\n')
            continue;
        if (c == '\r' || c == '\n') {
            g_ser_ignore_lf = (c == '\r');
            ser_puts("\r\n");
            if (g_ctx.ser_len > 0u) {
                g_ctx.ser_line[g_ctx.ser_len] = '\0';
                rec_exec_line(g_ctx.ser_line, true);
                g_ctx.ser_len = 0u;
            }
            ser_puts("] ");
        } else if (c == '\b' || c == 0x7fu) {
            if (g_ctx.ser_len > 0u) {
                g_ctx.ser_len--;
                ser_puts("\b \b");
            }
        } else if (c >= 0x20u && c <= 0x7eu && g_ctx.ser_len + 1u < sizeof(g_ctx.ser_line)) {
            g_ctx.ser_line[g_ctx.ser_len++] = (char)c;
            usb_serial_write(&c, 1u);
        }
    }
}

static void usb_poll_for_us(uint32_t us)
{
    for (auto t = timer_timeout_start_us(us); !timer_timeout_expired(t);)
        usb_poll();
}
#endif

[[noreturn]] static void launch_raw_payload(const exec_params_t *params, uint32_t tramp)
{
    usb_quiesce();
    io_set_backlight(false, 0u);
    display_quiesce();
    exec_jump_relocated(params, tramp);
}

#ifndef NUDFU
static void handle_pending_recovery_actions()
{
    if (g_ctx.pending_reboot) {
        g_ctx.pending_reboot = false;
        puts("\x1b[33mrebooting...\x1b[0m");
        usb_poll_for_us(20'000u);
        usb_quiesce();
        io_reboot();
    }

    if (g_ctx.pending_go) {
        uint32_t addr = g_ctx.pending_addr, len = g_ctx.pending_len;
        g_ctx.pending_go = false;
        usb_poll_for_us(15'000u);

        exec_params_t params = {};
        uint32_t tramp = 0u;
        const char *err = nullptr;
        if (prepare_raw_payload(addr, len, &params, &tramp, &err))
            launch_raw_payload(&params, tramp);
        log_err((err != nullptr) ? err : "go failed");
    }

    if (g_ctx.pending_bootx) {
        g_ctx.pending_bootx = false;
        usb_poll_for_us(15'000u);

        char bootx_args[256];
        const char *env_ba = rec_env_get("boot-args");
        strlcpy(bootx_args, (env_ba != nullptr) ? env_ba : "", (uint32_t)sizeof(bootx_args));
        bool args_ok = true;
        if (g_ctx.rd_size > 0u && strstr(bootx_args, "nand-enable-reformat") == nullptr) {
            static constexpr char REFORMAT_ARG[] = "nand-enable-reformat=1 -progress";
            size_t cur_len = strlen(bootx_args);
            size_t need = ((cur_len > 0u) ? 1u : 0u) + (sizeof(REFORMAT_ARG) - 1u);
            if (cur_len >= sizeof(bootx_args) || need >= sizeof(bootx_args) - cur_len) {
                args_ok = false;
            } else {
                if (cur_len > 0u)
                    strlcat(bootx_args, " ", (uint32_t)sizeof(bootx_args));
                strlcat(bootx_args, REFORMAT_ARG, (uint32_t)sizeof(bootx_args));
            }
        }

        if (!args_ok) {
            puts(REC_BANNER);
            log_err("bootx: boot-args too long for ramdisk flags");
        } else {
            io_set_color(0xffe5'e5e5u, 0xff00'0000u);
            io_clear();

            const char *err = nullptr;
            const void *rd = (g_ctx.rd_size > 0u) ? (const void *)(uintptr_t)g_ctx.rd_buf : nullptr;
            const uint8_t *th = g_ctx.has_ticket_hash ? g_ctx.ticket_hash : nullptr;
            boot_xnu_mem(&g_pending_img,
                         (const void *)(uintptr_t)g_ctx.dt_buf,
                         g_ctx.dt_size,
                         rd,
                         g_ctx.rd_size,
                         bootx_args,
                         th,
                         false,
                         false,
                         &err);
            puts(REC_BANNER);
            log_err((err != nullptr) ? err : "bootx failed");
        }
    }

    if (g_ctx.pending_fsboot) {
        g_ctx.pending_fsboot = false;
        usb_poll_for_us(15'000u);

        const char *kp = rec_env_get("boot-path");
        if (kp == nullptr || !io_fs_is_file(kp))
            kp = "/boot/mach_kernel";
        const char *err = nullptr;
        boot_xnu_from_fs(kp, "/boot/DeviceTree.bin", rec_env_get("boot-args"), &err);
        puts(REC_BANNER);
        log_err((err != nullptr) ? err : "fsboot failed");
    }
}
#endif

static bool run_usb_loop([[maybe_unused]] bool is_recovery)
{
    btn_wait_release(BTN_POWER);

    for (;;) {
        usb_poll();

#ifndef NUDFU
        if (!is_recovery)
#endif
        {
            bool cable = usb_cable_connected();
            if (g_cm8.last_cable && !cable) {
                memset_explicit(&g_cm8, 0, (uint32_t)sizeof(g_cm8));
                g_ctx.total_rx = 0u;
                g_ctx.dfu_rx_started = false;
                g_ctx.dfu_done = false;
                g_ctx.dfu_state = DFU_ST_IDLE;
                g_ctx.dfu_status = DFU_ERR_OK;
            }
            g_cm8.last_cable = cable;
        }

#ifndef NUDFU
        if (!is_recovery && g_ctx.dfu_done)
#else
        if (g_ctx.dfu_done)
#endif
        {
            exec_params_t params = {};
            uint32_t tramp = 0u;
            const char *err = nullptr;
            if (prepare_raw_payload(g_ctx.rx_base, g_ctx.total_rx, &params, &tramp, &err)) {
                printf("\x1b[32mdfu: booting 0x%08x\x1b[0m\n", params.entry);
                timer_delay_us(50'000u);
                launch_raw_payload(&params, tramp);
            }
            if (err != nullptr)
                log_err(err);
            else if (!g_cm8.reported)
                log_err("payload launch failed");
            g_ctx.dfu_status = g_cm8.blocked ? DFU_ERR_STALLEDPKT : DFU_ERR_ADDRESS;
            g_ctx.dfu_state = DFU_ST_ERROR;
            g_ctx.dfu_done = false;
        }

#ifndef NUDFU
        if (is_recovery)
            handle_pending_recovery_actions();
#endif

        if (btn_pressed(BTN_POWER)) {
            uint32_t held_ms = 0u;
            while (btn_pressed(BTN_POWER) && held_ms < POWER_HOLD_REBOOT_MS) {
                usb_poll();
                timer_delay_us(1'000u);
                held_ms++;
            }
            if (held_ms >= POWER_HOLD_REBOOT_MS) {
                puts("\x1b[33mrebooting...\x1b[0m");
                usb_quiesce();
                io_reboot();
            }
#ifndef NUDFU
            btn_wait_release(BTN_POWER);
            usb_quiesce();
            io_console_reset();
            return false;
#else
            btn_wait_release(BTN_POWER);
#endif
        }
    }
}

static bool usb_fatal_no_mem(const char *msg)
{
    io_set_color(0xffff'0000u, 0xff00'0000u);
    io_clear();
    puts(msg);
    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
#ifdef NUDFU
    puts("Hold Power to reboot...");
    for (;;) {
        if (btn_pressed(BTN_POWER)) {
            uint32_t held_ms = 0u;
            while (btn_pressed(BTN_POWER) && held_ms < POWER_HOLD_REBOOT_MS) {
                timer_delay_us(1'000u);
                held_ms++;
            }
            if (held_ms >= POWER_HOLD_REBOOT_MS)
                io_reboot();
        }
        timer_delay_us(1'000u);
    }
#else
    puts("Press any button...");
    io_btn_wait_click();
    io_console_reset();
    return false;
#endif
}

#ifndef NUDFU
static void pick_first_region(const uint32_t *sizes,
                              size_t n,
                              uint32_t avoid[4][2],
                              uint32_t *ac,
                              uint32_t *out_addr,
                              uint32_t *out_cap)
{
    for (size_t i = 0u; i < n; i++) {
        if (pick_region(sizes[i], avoid, *ac, DRAM_LOW_RESERVED_END, out_addr)) {
            *out_cap = sizes[i];
            avoid[*ac][0] = *out_addr;
            avoid[*ac][1] = sizes[i];
            (*ac)++;
            return;
        }
    }
}
#endif

bool dfu_boot()
{
    memset_explicit(&g_ctx, 0, (uint32_t)sizeof(g_ctx));
    memset_explicit(&g_cm8, 0, (uint32_t)sizeof(g_cm8));
    g_ctx.dfu_state = DFU_ST_IDLE;
    g_ctx.dfu_status = DFU_ERR_OK;

    static constexpr uint32_t SIZES[] = {64u << 20, 32u << 20, 16u << 20, 4u << 20, 1u << 20};
    for (size_t i = 0u; i < countof(SIZES); i++) {
        if (exec_pick_staging(SIZES[i], 0u, 0u, &g_ctx.rx_base)) {
            g_ctx.rx_cap = SIZES[i];
            break;
        }
    }
    if (g_ctx.rx_cap == 0u)
        return usb_fatal_no_mem("error: no staging memory in DRAM");

    init_usb_serial_id(false);

    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    io_clear();
#ifdef NUDFU
    puts("\x1b[1;36mnuloader dfu\x1b[0m  \x1b[90m(Hold Power: reboot)\x1b[0m\n");
#else
    puts("\x1b[1;36mnuloader dfu\x1b[0m  \x1b[90m(Power: exit, Hold Power: reboot)\x1b[0m\n");
#endif

    static const usb_callbacks_t DFU_CBS = {
        .on_dfu_dnload_start = dfu_cb_dnload_start,
        .on_dfu_dnload_chunk = dfu_cb_dnload_chunk,
        .on_dfu_eof = dfu_cb_eof,
        .on_dfu_getstatus = dfu_cb_getstatus,
        .on_dfu_getstate = dfu_cb_getstate,
        .on_dfu_reset_state = dfu_cb_reset_state,
        .on_string_req = dfu_cb_string_req,
        .on_dfu_partial_abort = dfu_cb_partial_abort,
        .on_bus_reset = dfu_cb_bus_reset,
        .on_event = common_cb_event,
    };
    usb_init(USB_MODE_DFU, g_serial_str, g_nonce_str, &DFU_CBS, nullptr);
    g_cm8.last_cable = usb_cable_connected();
    puts(g_cm8.last_cable ? "usb: waiting for host" : "usb: waiting for cable");
    return run_usb_loop(false);
}

#ifndef NUDFU
bool recovery_boot()
{
    memset_explicit(&g_ctx, 0, (uint32_t)sizeof(g_ctx));

    static constexpr uint32_t LOAD_SIZES[] = {64u << 20, 32u << 20, 16u << 20};
    static constexpr uint32_t WORK_SIZES[] = {48u << 20, 32u << 20, 16u << 20};
    static constexpr uint32_t RD_SIZES[] = {64u << 20, 32u << 20, 16u << 20};

    uint32_t avoid[4][2] = {}, ac = 0u;
    pick_first_region(LOAD_SIZES, countof(LOAD_SIZES), avoid, &ac, &g_ctx.rx_base, &g_ctx.rx_cap);
    pick_first_region(
        WORK_SIZES, countof(WORK_SIZES), avoid, &ac, &g_ctx.work_buf, &g_ctx.work_cap);
    pick_first_region(RD_SIZES, countof(RD_SIZES), avoid, &ac, &g_ctx.rd_buf, &g_ctx.rd_cap);
    if (pick_region(2u << 20, avoid, ac, DRAM_LOW_RESERVED_END, &g_ctx.dt_buf)) {
        g_ctx.dt_cap = 2u << 20;
        avoid[ac][0] = g_ctx.dt_buf;
        avoid[ac][1] = g_ctx.dt_cap;
        ac++;
    }
    g_rec_pic_buf = 0u;
    pick_region(REC_PIC_MAX_SIZE, avoid, ac, DRAM_LOW_RESERVED_END, &g_rec_pic_buf);

    if (g_ctx.rx_cap == 0u || g_ctx.work_cap == 0u || g_ctx.rd_cap == 0u || g_ctx.dt_cap == 0u ||
        g_rec_pic_buf == 0u)
        return usb_fatal_no_mem("error: not enough free DRAM buffers");

    init_usb_serial_id(true);
    g_rec_bg = 0xff00'0000u;
    g_rec_pic_len = 0u;
    g_ser_ignore_lf = false;
    rec_env_init_defaults();

    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    io_clear();
    puts(REC_BANNER);

    static const usb_callbacks_t REC_CBS = {
        .on_vendor_cmd = rec_cb_vendor_cmd,
        .on_get_cmd_result = rec_cb_get_cmd_result,
        .on_bulk_rx_start = rec_cb_bulk_rx_start,
        .on_bulk_rx_done = rec_cb_bulk_rx_done,
        .on_serial_rx = rec_cb_serial_rx,
        .on_serial_state = rec_cb_serial_state,
        .on_event = common_cb_event,
    };
    usb_init(USB_MODE_RECOVERY, g_serial_str, g_nonce_str, &REC_CBS, nullptr);
    puts(usb_cable_connected() ? "usb: waiting for host" : "usb: waiting for cable");
    return run_usb_loop(true);
}
#endif
