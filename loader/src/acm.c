#include <acm.h>
#include <boot.h>
#include <config.h>
#include <devicetree.h>
#include <dfu.h>
#include <display.h>
#include <exec.h>
#include <fs.h>
#include <gpio.h>
#include <hw_regs.h>
#include <i2c.h>
#include <io.h>
#include <mmio.h>
#include <pmgr.h>
#include <timer.h>
#include <usb.h>

#include <stdarg.h>
#include <stdcountof.h>
#include <stddefer.h>
#include <string.h>

constexpr uint32_t ACM_LINE_CAP = 512u;
constexpr uint32_t ACM_HIST_CAP = 8u;
constexpr uint32_t ACM_RX_RING_CAP = 2048u;
constexpr uint32_t ACM_TX_WAIT_US = 500'000u;
constexpr uint32_t ACM_MAX_DUMP = 64u * 1024u;
constexpr uint32_t ACM_MAX_XFER = 64u * 1024u * 1024u;

typedef enum : uint32_t {
    ACM_PEND_NONE = 0u,
    ACM_PEND_REBOOT = 1u,
    ACM_PEND_DFU = 2u,
    ACM_PEND_RECOVERY = 3u,
} acm_pend_t;

typedef struct {
    acm_pend_t pending;
    uint32_t line_len;
    uint32_t line_pos;
    uint32_t hist_count;
    uint32_t hist_write;
    int32_t hist_pos;
    uint32_t esc_state;
    uint32_t esc_param;
    uint32_t raw_rx_addr;
    uint32_t raw_rx_len;
    uint32_t raw_rx_got;
    uint32_t rx_head;
    uint32_t rx_tail;
    bool running;
    bool shell_open;
    bool reopen_shell;
    bool con_open;
    bool screen_owned;
    bool need_menu_redraw;
    bool cancel_autoboot;
    bool echo;
    bool prompt;
    bool dtr_banner;
    bool raw_rx_active;
    bool raw_rx_done;
    bool line_ready;
    bool cancel_line;
    bool clear_redraw;
    bool eof_exit;
    bool ignore_next_lf;
    uint8_t pad[3];
    char line[ACM_LINE_CAP];
    char exec_line[ACM_LINE_CAP];
    char hist[ACM_HIST_CAP][ACM_LINE_CAP];
} acm_state_t;

typedef struct {
    uint8_t buf[64];
    uint64_t total_len;
    uint32_t state[5];
    uint32_t buf_len;
} acm_sha1_t;

static acm_state_t g_acm;
static bool g_acm_inited;
static char g_acm_serial[64];
[[gnu::section(".noinit")]] static uint8_t g_io_buf[4096];
[[gnu::section(".noinit")]] static uint8_t g_acm_rx_ring[ACM_RX_RING_CAP];
[[gnu::section(".noinit")]] static boot_entry_t g_entries[MAX_BOOT_ENTRIES];
[[gnu::section(".noinit")]] static char g_fmt_buf[1024];

static inline uint32_t le32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
static inline uint32_t be32(const void *p) { return __builtin_bswap32(le32(p)); }
static inline bool eq_ci(const char *a, const char *b) { return !strcasecmp(a, b); }

static void append_hex(char *dst, uint32_t cap, uint64_t val, uint32_t digits, bool upper)
{
    const char *hex = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    uint32_t pos = (uint32_t)strlen(dst);
    for (uint32_t i = digits; i-- > 0u && pos + 1u < cap;)
        dst[pos++] = hex[(uint32_t)((val >> (i * 4u)) & 0xfu)];
    if (pos < cap)
        dst[pos] = '\0';
}

static bool parse_u64(const char *s, uint64_t *out)
{
    if (s == nullptr || *s == '\0' || out == nullptr)
        return false;
    uint64_t base = 10ull, val = 0ull;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16ull;
        s += 2;
    }
    if (*s == '\0')
        return false;
    for (; *s != '\0'; s++) {
        char c = *s;
        uint8_t lc = (uint8_t)c | 0x20u;
        uint64_t d;
        if (c >= '0' && c <= '9')
            d = (uint64_t)(c - '0');
        else if (base == 16ull && lc >= 'a' && lc <= 'f')
            d = (uint64_t)(lc - 'a') + 10ull;
        else
            return false;
        if (val > (0xffff'ffff'ffff'ffffull - d) / base)
            return false;
        val = val * base + d;
    }
    *out = val;
    return true;
}

static bool parse_u32(const char *s, uint32_t *out)
{
    uint64_t v = 0ull;
    if (!parse_u64(s, &v) || v > 0xffff'ffffull)
        return false;
    *out = (uint32_t)v;
    return true;
}

static bool parse_bool(const char *s, bool *out)
{
    if (eq_ci(s, "1") || eq_ci(s, "on") || eq_ci(s, "true") || eq_ci(s, "yes")) {
        *out = true;
        return true;
    }
    if (eq_ci(s, "0") || eq_ci(s, "off") || eq_ci(s, "false") || eq_ci(s, "no")) {
        *out = false;
        return true;
    }
    return false;
}

static bool dram_writable(uint32_t addr, uint32_t len)
{
    uint32_t self_s = (uint32_t)exec_self_start();
    uint32_t self_sz = (uint32_t)(exec_self_end() - exec_self_start());
    return exec_in_dram(addr, len) && !exec_ranges_overlap(addr, len, self_s, self_sz) &&
           !exec_ranges_overlap(addr, len, (uint32_t)VRAM_BASE, RESERVED_TOP_SIZE);
}

static bool mmio_range_ok(uint32_t addr, uint32_t len)
{
    constexpr uint32_t MMIO_BASE = 0x3000'0000u;
    constexpr uint32_t MMIO_END = 0x4000'0000u;
    return len != 0u && addr >= MMIO_BASE && ((uint64_t)addr + len) <= MMIO_END;
}

static uint64_t get_ecid(uint32_t *out_lo, uint32_t *out_hi, uint32_t *out_rev)
{
    uint32_t lo = mmio_read32(CHIPID_BASE + CHIPID_ECIDLO);
    uint32_t hi = mmio_read32(CHIPID_BASE + CHIPID_ECIDHI);
    if (out_lo != nullptr)
        *out_lo = lo;
    if (out_hi != nullptr)
        *out_hi = hi;
    if (out_rev != nullptr)
        *out_rev = (((hi >> 13) & 0x7u) << 4) | ((hi >> 10) & 0x7u);
    return ((uint64_t)(lo & ((1u << 21) - 1u)) << 21) | ((uint64_t)((lo >> 21u) & 0x1fu) << 16) |
           ((uint64_t)((hi >> 2u) & 0xffu) << 8) | ((uint64_t)((lo >> 26u) & 0x3fu) << 2) |
           (uint64_t)(hi & 0x3u);
}

static void sha1_blk(uint32_t s[5], const uint8_t b[64])
{
    uint32_t w[80];
    for (uint32_t i = 0u; i < 16u; i++)
        w[i] = be32(b + i * 4u);
    for (uint32_t i = 16u; i < 80u; i++)
        w[i] = __builtin_rotateleft32(w[i - 3u] ^ w[i - 8u] ^ w[i - 14u] ^ w[i - 16u], 1u);
    uint32_t a = s[0], c0 = s[1], c = s[2], d = s[3], e = s[4];
    for (uint32_t i = 0u; i < 80u; i++) {
        uint32_t f = (i < 20u)   ? ((c0 & c) | ((~c0) & d))
                     : (i < 40u) ? (c0 ^ c ^ d)
                     : (i < 60u) ? ((c0 & c) | (c0 & d) | (c & d))
                                 : (c0 ^ c ^ d);
        uint32_t k = (i < 20u)   ? 0x5a82'7999u
                     : (i < 40u) ? 0x6ed9'eba1u
                     : (i < 60u) ? 0x8f1b'bcdcu
                                 : 0xca62'c1d6u;
        uint32_t t = __builtin_rotateleft32(a, 5u) + f + e + k + w[i];
        e = d;
        d = c;
        c = __builtin_rotateleft32(c0, 30u);
        c0 = a;
        a = t;
    }
    s[0] += a;
    s[1] += c0;
    s[2] += c;
    s[3] += d;
    s[4] += e;
}

static void sha1_init(acm_sha1_t *c)
{
    c->state[0] = 0x6745'2301u;
    c->state[1] = 0xefcd'ab89u;
    c->state[2] = 0x98ba'dcfeu;
    c->state[3] = 0x1032'5476u;
    c->state[4] = 0xc3d2'e1f0u;
    c->total_len = 0ull;
    c->buf_len = 0u;
}

static void sha1_update(acm_sha1_t *c, const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    c->total_len += len;
    while (len > 0u) {
        uint32_t take = (len < 64u - c->buf_len) ? len : (64u - c->buf_len);
        memcpy(c->buf + c->buf_len, p, take);
        c->buf_len += take;
        p += take;
        len -= take;
        if (c->buf_len == 64u) {
            sha1_blk(c->state, c->buf);
            c->buf_len = 0u;
        }
    }
}

static void sha1_final(acm_sha1_t *c, uint8_t out[20])
{
    uint64_t bits = c->total_len * 8ull;
    uint8_t pad = 0x80u, zero = 0u, lbe[8];
    sha1_update(c, &pad, 1u);
    while (c->buf_len != 56u)
        sha1_update(c, &zero, 1u);
    for (uint32_t i = 0u; i < 8u; i++)
        lbe[i] = (uint8_t)(bits >> ((7u - i) * 8u));
    sha1_update(c, lbe, 8u);
    for (uint32_t i = 0u; i < 5u; i++) {
        uint32_t w = __builtin_bswap32(c->state[i]);
        memcpy(out + i * 4u, &w, 4u);
    }
}

static bool acm_write_all(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    while (len > 0u) {
        if (!usb_serial_active())
            return false;
        uint32_t sp = usb_serial_tx_free();
        if (sp == 0u) {
            auto t = timer_timeout_start_us(ACM_TX_WAIT_US);
            while (usb_serial_active() && (sp = usb_serial_tx_free()) == 0u) {
                usb_poll();
                if (timer_timeout_expired(t))
                    return false;
            }
            if (sp == 0u)
                return false;
        }
        uint32_t n = (len < sp) ? len : sp;
        usb_serial_write(p, n);
        p += n;
        len -= n;
        usb_poll();
    }
    return true;
}

static void acm_puts(const char *s)
{
    if (s != nullptr && s[0] != '\0')
        acm_write_all(s, (uint32_t)strlen(s));
}
static void acm_crlf(const char *s)
{
    acm_puts(s);
    acm_puts("\r\n");
}

static uint32_t f_ch(uint32_t pos, char c)
{
    if (pos + 1u < sizeof(g_fmt_buf))
        g_fmt_buf[pos] = c;
    return pos + 1u;
}

static uint32_t f_str(uint32_t pos, const char *s, uint32_t w, bool left)
{
    if (s == nullptr)
        s = "(null)";
    uint32_t n = (uint32_t)strlen(s), pad = (w > n) ? (w - n) : 0u;
    if (!left)
        for (uint32_t i = 0u; i < pad; i++)
            pos = f_ch(pos, ' ');
    for (uint32_t i = 0u; i < n; i++)
        pos = f_ch(pos, s[i]);
    if (left)
        for (uint32_t i = 0u; i < pad; i++)
            pos = f_ch(pos, ' ');
    return pos;
}

static uint32_t f_num(uint32_t pos,
                      uint64_t v,
                      uint32_t base,
                      bool up,
                      bool neg,
                      uint32_t w,
                      bool zp,
                      bool left)
{
    char tmp[64];
    uint32_t d = 0u;
    do {
        uint32_t r = (uint32_t)(v % base);
        v /= base;
        tmp[d++] = (char)((r < 10u) ? ('0' + r) : ((up ? 'A' : 'a') + (r - 10u)));
    } while (v != 0ull);
    uint32_t pad = (w > d + (neg ? 1u : 0u)) ? (w - d - (neg ? 1u : 0u)) : 0u;
    if (!left && !zp)
        for (uint32_t i = 0u; i < pad; i++)
            pos = f_ch(pos, ' ');
    if (neg)
        pos = f_ch(pos, '-');
    if (!left && zp)
        for (uint32_t i = 0u; i < pad; i++)
            pos = f_ch(pos, '0');
    while (d > 0u)
        pos = f_ch(pos, tmp[--d]);
    if (left)
        for (uint32_t i = 0u; i < pad; i++)
            pos = f_ch(pos, ' ');
    return pos;
}

[[gnu::format(printf, 1, 2)]] static void acm_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    uint32_t pos = 0u;
    for (const char *p = fmt; *p != '\0';) {
        if (*p != '%') {
            pos = f_ch(pos, *p++);
            continue;
        }
        if (*++p == '\0')
            break;
        bool left = false, zp = false;
        for (; *p == '-' || *p == '0'; p++)
            if (*p == '-')
                left = true;
            else
                zp = true;
        if (left)
            zp = false;
        uint32_t w = 0u, lm = 0u;
        for (; *p >= '0' && *p <= '9'; p++)
            w = w * 10u + (uint32_t)(*p - '0');
        for (; *p == 'l'; p++)
            lm++;
        if (*p == '\0')
            break;
        char sp = *p++;
        if (sp == '%')
            pos = f_ch(pos, '%');
        else if (sp == 'c')
            pos = f_ch(pos, (char)va_arg(ap, int));
        else if (sp == 's')
            pos = f_str(pos, va_arg(ap, const char *), w, left);
        else if (sp == 'd' || sp == 'i') {
            int64_t sv = (lm >= 2u)   ? va_arg(ap, long long)
                         : (lm == 1u) ? (int64_t)va_arg(ap, long)
                                      : (int64_t)va_arg(ap, int);
            pos = f_num(pos,
                        (sv < 0) ? (0ull - (uint64_t)sv) : (uint64_t)sv,
                        10u,
                        false,
                        sv < 0,
                        w,
                        zp,
                        left);
        } else if (sp == 'u' || sp == 'x' || sp == 'X' || sp == 'o') {
            uint64_t uv = (lm >= 2u)   ? va_arg(ap, unsigned long long)
                          : (lm == 1u) ? (uint64_t)va_arg(ap, unsigned long)
                                       : (uint64_t)va_arg(ap, unsigned int);
            uint32_t base = (sp == 'u') ? 10u : (sp == 'o') ? 8u : 16u;
            pos = f_num(pos, uv, base, sp == 'X', false, w, zp, left);
        } else if (sp == 'p') {
            pos = f_str(pos, "0x", 0u, false);
            pos = f_num(pos,
                        (uint64_t)(uintptr_t)va_arg(ap, const void *),
                        16u,
                        false,
                        false,
                        (w > 2u) ? (w - 2u) : 8u,
                        true,
                        left);
        } else {
            pos = f_ch(f_ch(pos, '%'), sp);
        }
    }
    va_end(ap);
    uint32_t n = (pos < sizeof(g_fmt_buf)) ? pos : ((uint32_t)sizeof(g_fmt_buf) - 1u);
    g_fmt_buf[n] = '\0';
    acm_write_all(g_fmt_buf, n);
}

static void acm_err(const char *m) { acm_printf("\x1b[31merr: %s\x1b[0m\r\n", m); }
static void acm_prompt()
{
    if (g_acm.prompt)
        acm_puts("\x1b[1;36mnu>\x1b[0m ");
}

static void acm_print_sha1(const uint8_t d[20])
{
    char h[41] = {};
    for (uint32_t i = 0u; i < 20u; i++)
        append_hex(h, (uint32_t)sizeof(h), d[i], 2u, false);
    acm_puts(h);
}

static void acm_hexdump(const void *data, uint32_t len, uint64_t base)
{
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t off = 0u; off < len; off += 16u) {
        acm_printf("%08llx: ", (unsigned long long)(base + off));
        for (uint32_t i = 0u; i < 16u; i++) {
            if (off + i < len)
                acm_printf("%02x ", (uint32_t)p[off + i]);
            else
                acm_puts("   ");
            if (i == 7u)
                acm_puts(" ");
        }
        acm_puts("|");
        for (uint32_t i = 0u; i < 16u && off + i < len; i++) {
            char c = (p[off + i] >= 0x20u && p[off + i] <= 0x7eu) ? (char)p[off + i] : '.';
            acm_write_all(&c, 1u);
        }
        acm_crlf("|");
    }
}

static void acm_open_console()
{
    if (!g_acm.con_open) {
        g_acm.con_open = true;
        g_acm.screen_owned = true;
        g_acm.cancel_autoboot = true;
        io_set_color(0xffe5'e5e5u, 0xff00'0000u);
        io_clear();
        puts("\x1b[1;36mnuloader console\x1b[0m  \x1b[90m(Power: menu)\x1b[0m\n");
    }
}

static bool acm_splash_read(void *ctx, void *buf, uint32_t len, uint32_t *out)
{
    return io_fs_read((fs_file_t *)ctx, buf, len, out);
}

static void cmd_help(const char *group)
{
    static const struct {
        const char *name;
        const char *body;
    } SECTIONS[] = {
        {"sys",
         "  \x1b[36mhelp [group]\x1b[0m                   show this help\r\n"
         "  \x1b[36mclear | cls\x1b[0m                    clear terminal\r\n"
         "  \x1b[36mecho [on|off|<text>]\x1b[0m           toggle echo or print text\r\n"
         "  \x1b[36mprompt <on|off>\x1b[0m                toggle prompt\r\n"
         "  \x1b[36minfo\x1b[0m                           SoC, clocks, memory, USB, fs summary\r\n"
         "  \x1b[36muptime\x1b[0m                         time since boot\r\n"
         "  \x1b[36mbtns\x1b[0m                           button states\r\n"
         "  \x1b[36mmenu\x1b[0m                           return screen to boot menu\r\n"
         "  \x1b[36mdfu | recovery\x1b[0m                 enter USB kDFU / Recovery mode\r\n"
         "  \x1b[36mreboot | reset\x1b[0m                 watchdog reboot\r\n"
         "  \x1b[36mexit | quit\x1b[0m                    close shell session (^D on empty "
         "line)\r\n"},
        {"disp",
         "  \x1b[36mbl [on|off|<0..2047>]\x1b[0m          backlight control\r\n"
         "  \x1b[36mbg <r g b | argb>\x1b[0m              fill screen with solid color\r\n"
         "  \x1b[36mrect <x y w h argb>\x1b[0m            fill rectangle\r\n"
         "  \x1b[36msplash <path> [0|90|-90] [bg]\x1b[0m  draw iBootIm splash\r\n"
         "  \x1b[36mcon [show|hide|clear|<text>]\x1b[0m   on-screen console control\r\n"
         "  \x1b[36mcon color <fg> <bg>\x1b[0m            set console ARGB colors\r\n"
         "  \x1b[36mconclear\x1b[0m                       alias for 'con clear'\r\n"
         "  \x1b[36mpanel\x1b[0m                          panel ID & calibration info\r\n"},
        {"mem",
         "  \x1b[36mmd <addr> [len]\x1b[0m                hex dump (DRAM or MMIO)\r\n"
         "  \x1b[36mmr8|mr16|mr32 <addr>\x1b[0m           read value\r\n"
         "  \x1b[36mmw8|mw16|mw32 <addr> <val>\x1b[0m     write value\r\n"
         "  \x1b[36mmemset <addr> <val> <len>\x1b[0m      fill DRAM range\r\n"
         "  \x1b[36mmemcpy <dst> <src> <len>\x1b[0m       copy DRAM range\r\n"
         "  \x1b[36mmemcmp <a> <b> <len>\x1b[0m           compare DRAM ranges\r\n"
         "  \x1b[36msha1 <addr> <len>\x1b[0m              SHA-1 of DRAM range\r\n"
         "  \x1b[36mmget <addr> <len>\x1b[0m              download binary (DATA <n> + bytes)\r\n"
         "  \x1b[36mmput <addr> <len>\x1b[0m              upload binary (READY <n> + bytes)\r\n"},
        {"hw",
         "  \x1b[36mi2c scan\x1b[0m                       probe I2C0 bus\r\n"
         "  \x1b[36mi2c r <addr7> <reg> [n]\x1b[0m        read register(s)\r\n"
         "  \x1b[36mi2c w <addr7> <reg> <val>\x1b[0m      write register\r\n"
         "  \x1b[36mgpio r <pin>\x1b[0m                   read pin\r\n"
         "  \x1b[36mgpio cfg <pin> <in|alt0>\x1b[0m       configure pin\r\n"
         "  \x1b[36mgpio w <pin> <0|1>\x1b[0m             drive pin\r\n"
         "  \x1b[36mpmgr ps <id> [on|reset [us]]\x1b[0m   power gate status/control\r\n"
         "  \x1b[36mpmgr clk <id> [on|div <n>]\x1b[0m     clock gate status/control\r\n"
         "  \x1b[36mpll3 | mhz\x1b[0m                     PLL3 freq / CPU clock estimate\r\n"},
        {"fs",
         "  \x1b[36mfsinfo\x1b[0m                         HFS+/YAFTL/NAND summary\r\n"
         "  \x1b[36mls [path]\x1b[0m                      list directory\r\n"
         "  \x1b[36mstat | lstat <path>\x1b[0m            inode metadata\r\n"
         "  \x1b[36mreadlink <path>\x1b[0m                read symlink target\r\n"
         "  \x1b[36mcat <path> [max]\x1b[0m               print file\r\n"
         "  \x1b[36mfhd <path> [off] [len]\x1b[0m         hex dump file slice\r\n"
         "  \x1b[36mfget <path> [off] [len]\x1b[0m        download file slice (DATA <n> + "
         "bytes)\r\n"
         "  \x1b[36mfsha1 <path>\x1b[0m                   SHA-1 of file\r\n"
         "  \x1b[36mfload <path> <addr>\x1b[0m            load file into DRAM\r\n"
         "  \x1b[36msyscfg [4c-tag]\x1b[0m                SysCfg summary or dump key\r\n"},
        {"boot",
         "  \x1b[36mentries\x1b[0m                        list loader.conf entries\r\n"
         "  \x1b[36mboot <idx|id>\x1b[0m                  boot configured entry\r\n"
         "  \x1b[36mbootxnu <k> [dt] [args]\x1b[0m        boot XNU from filesystem\r\n"
         "  \x1b[36mexec <path> <load> [entry]\x1b[0m     boot raw binary from filesystem\r\n"
         "  \x1b[36mgo <addr> <len> [dst] [ent]\x1b[0m    jump to payload in DRAM\r\n"
         "     \x1b[90m[a0] [a1] [a2]\x1b[0m\r\n"
         "  \x1b[36mdtcheck <addr> <len>\x1b[0m           validate DeviceTree\r\n"
         "  \x1b[36mmachoinfo <addr> <len>\x1b[0m         inspect 32-bit Mach-O\r\n"},
    };

    if (group == nullptr || group[0] == '\0')
        acm_crlf("\x1b[1;36mnuloader acm\x1b[0m \x1b[90m-- command reference\x1b[0m\r\n");

    bool matched = false;
    for (size_t i = 0u; i < countof(SECTIONS); i++) {
        if (group != nullptr && group[0] != '\0' && !eq_ci(group, SECTIONS[i].name))
            continue;
        matched = true;
        acm_printf("\x1b[1;33m%s\x1b[0m\r\n", SECTIONS[i].name);
        acm_puts(SECTIONS[i].body);
        if (group == nullptr || group[0] == '\0')
            acm_puts("\r\n");
    }
    if (!matched) {
        acm_err("unknown group (sys|disp|mem|hw|fs|boot)");
        return;
    }
    if (group == nullptr || group[0] == '\0')
        acm_crlf("\x1b[90mkeys: ^A/^E home/end  ^K/^U/^W kill  ^L redraw  ^C cancel  "
                 "^D del/exit  arrows\x1b[0m");
}

static void cmd_info()
{
    uint32_t lo = 0u, hi = 0u, rev = 0u;
    uint64_t ecid = get_ecid(&lo, &hi, &rev);
    uint32_t f0 = mmio_read32(CHIPID_BASE), f1 = mmio_read32(CHIPID_BASE + 4u);
    acm_printf("soc:    s5l8940x rev 0x%02x  ecid=0x%016llx  die=%08x:%08x\r\n",
               rev,
               (unsigned long long)ecid,
               lo,
               hi);
    acm_printf("clocks: cpu_bin=0x%03x soc_bin=0x%03x cpu~=%u MHz pll3=%u Hz\r\n",
               (uint32_t)(((((uint64_t)f1 << 32u) | f0) >> 28u) & 0x1ffu),
               (f1 >> 5u) & 0x1ffu,
               pmgr_measure_cpu_mhz(),
               pmgr_get_pll3_freq());
    acm_printf("mem:    self=%08x..%08x (%u B) dram=%08x..%08x vram=%08x\r\n",
               (uint32_t)exec_self_start(),
               (uint32_t)exec_self_end(),
               (uint32_t)(exec_self_end() - exec_self_start()),
               DRAM_BASE,
               DRAM_END,
               (uint32_t)VRAM_BASE);
    acm_printf("usb:    core=0x%04x speed=%s cfg=%u dtr=%u  uptime=%llu ms  bl=%s(%u)\r\n",
               usb_core_rev(),
               (usb_get_speed() == USB_SPEED_HIGH)   ? "HS"
               : (usb_get_speed() == USB_SPEED_FULL) ? "FS"
                                                     : "none",
               usb_is_configured() ? 1u : 0u,
               usb_serial_dtr() ? 1u : 0u,
               (unsigned long long)io_uptime_ms(),
               io_backlight_on() ? "on" : "off",
               (uint32_t)io_backlight_level());
    fs_info_t fi;
    if (io_fs_info(&fi))
        acm_printf("fs:     \"%s\" part=%llu B blk=%u aes=%u syscfg=%u nand=0x%08x\r\n",
                   fi.volume_name,
                   (unsigned long long)fi.part_size,
                   fi.block_size,
                   fi.aes_mode,
                   fs_syscfg_key_count(),
                   fs_nand_readid());
    else
        acm_crlf("fs:     not mounted");
}

static void cmd_md(uint32_t argc, char *const argv[])
{
    uint32_t addr = 0u, len = 64u;
    if (argc < 2u || !parse_u32(argv[1], &addr) || (argc >= 3u && !parse_u32(argv[2], &len))) {
        acm_err("usage: md <addr> [len]");
        return;
    }
    if (len == 0u)
        return;
    if (len > ACM_MAX_DUMP)
        len = ACM_MAX_DUMP;
    if (!exec_in_dram(addr, len)) {
        if (!mmio_range_ok(addr, len)) {
            acm_err("address outside DRAM/MMIO");
            return;
        }
        uint64_t w = (uint64_t)(addr & ~3u);
        uint64_t end = ((uint64_t)addr + len + 3ull) & ~3ull;
        if (end > 0x1'0000'0000ull)
            end = 0x1'0000'0000ull;
        uint32_t wl = (uint32_t)(end - w);
        for (uint32_t off = 0u; off < wl; off += 16u) {
            acm_printf("%08x:", (uint32_t)(w + off));
            for (uint32_t i = 0u; i < 16u && off + i < wl; i += 4u)
                acm_printf(" %08x", mmio_read32((uintptr_t)(w + off + i)));
            acm_puts("\r\n");
        }
        return;
    }
    for (uint32_t off = 0u; off < len; off += 256u)
        acm_hexdump((const void *)(uintptr_t)(addr + off),
                    (len - off > 256u) ? 256u : (len - off),
                    (uint64_t)(addr + off));
}

static void cmd_mrw(uint32_t w, bool write, uint32_t argc, char *const argv[])
{
    uint32_t addr = 0u, val = 0u;
    if (argc < (write ? 3u : 2u) || !parse_u32(argv[1], &addr) ||
        (write && !parse_u32(argv[2], &val))) {
        acm_err("invalid address/value");
        return;
    }
    if (w == 8u) {
        if (!exec_in_dram(addr, 1u)) {
            acm_err("DRAM only");
            return;
        }
        if (write)
            *(volatile uint8_t *)(uintptr_t)addr = (uint8_t)val;
        else
            acm_printf("0x%02x\r\n", (uint32_t)(*(const volatile uint8_t *)(uintptr_t)addr));
    } else if (w == 16u) {
        if ((addr & 1u) != 0u || !exec_in_dram(addr, 2u)) {
            acm_err("aligned DRAM only");
            return;
        }
        if (write)
            *(volatile uint16_t *)(uintptr_t)addr = (uint16_t)val;
        else
            acm_printf("0x%04x\r\n", (uint32_t)(*(const volatile uint16_t *)(uintptr_t)addr));
    } else {
        if ((addr & 3u) != 0u) {
            acm_err("4-byte alignment required");
            return;
        }
        if (!exec_in_dram(addr, 4u) && !mmio_range_ok(addr, 4u)) {
            acm_err("address outside DRAM/MMIO");
            return;
        }
        if (write)
            mmio_write32((uintptr_t)addr, val);
        else
            acm_printf("0x%08x\r\n", mmio_read32((uintptr_t)addr));
    }
}

static void cmd_i2c(uint32_t argc, char *const argv[])
{
    if (argc < 2u) {
        acm_err("i2c scan|r|w");
        return;
    }
    if (eq_ci(argv[1], "scan")) {
        uint32_t found = 0u;
        for (uint8_t a = 0x03u; a <= 0x77u; a++) {
            uint8_t v = 0u;
            if (i2c0_read_reg8(a, 0u, &v)) {
                acm_printf("  0x%02x (r0=0x%02x)\r\n", (uint32_t)a, (uint32_t)v);
                found++;
            }
        }
        acm_printf("%u device(s)\r\n", found);
    } else if (eq_ci(argv[1], "r") && argc >= 4u) {
        uint32_t a = 0u, r = 0u, n = 1u;
        if (!parse_u32(argv[2], &a) || !parse_u32(argv[3], &r) ||
            (argc >= 5u && !parse_u32(argv[4], &n)) || a > 0x7fu || r > 0xffu || n == 0u ||
            n > 256u - r) {
            acm_err("invalid i2c args");
            return;
        }
        for (uint32_t i = 0u; i < n; i++) {
            uint8_t v = 0u;
            if (!i2c0_read_reg8((uint8_t)a, (uint8_t)(r + i), &v)) {
                acm_printf("0x%02x: nack\r\n", r + i);
                return;
            }
            acm_printf("0x%02x: 0x%02x\r\n", r + i, (uint32_t)v);
        }
    } else if (eq_ci(argv[1], "w") && argc >= 5u) {
        uint32_t a = 0u, r = 0u, v = 0u;
        if (!parse_u32(argv[2], &a) || !parse_u32(argv[3], &r) || !parse_u32(argv[4], &v) ||
            a > 0x7fu || r > 0xffu || v > 0xffu) {
            acm_err("invalid i2c args");
            return;
        }
        if (!i2c0_write_reg8((uint8_t)a, (uint8_t)r, (uint8_t)v))
            acm_err("write failed");
    } else {
        acm_err("i2c scan|r|w");
    }
}

static void cmd_gpio(uint32_t argc, char *const argv[])
{
    uint32_t pin = 0u;
    if (argc < 3u || !parse_u32(argv[2], &pin) || pin >= 256u) {
        acm_err("invalid gpio args");
        return;
    }
    if (eq_ci(argv[1], "r")) {
        uint32_t raw = mmio_read32(GPIO_BASE + (uintptr_t)pin * 4u);
        acm_printf("pin %u: lvl=%u raw=0x%08x\r\n", pin, raw & 1u, raw);
    } else if (eq_ci(argv[1], "cfg") && argc >= 4u) {
        if (eq_ci(argv[3], "in"))
            gpio_cfg_input(pin);
        else if (eq_ci(argv[3], "alt0"))
            gpio_cfg_alt0(pin);
        else
            acm_err("in|alt0");
    } else if (eq_ci(argv[1], "w") && argc >= 4u) {
        uint32_t v = 0u;
        if (parse_u32(argv[3], &v) && v <= 1u)
            gpio_write(pin, v != 0u);
        else
            acm_err("0|1");
    } else {
        acm_err("gpio r|cfg|w");
    }
}

static void cmd_pmgr(uint32_t argc, char *const argv[])
{
    if (argc < 2u) {
        acm_err("pmgr ps|clk|pll3|mhz");
        return;
    }
    if (eq_ci(argv[1], "pll3")) {
        acm_printf("%u Hz\r\n", pmgr_get_pll3_freq());
        return;
    }
    if (eq_ci(argv[1], "mhz")) {
        acm_printf("~%u MHz\r\n", pmgr_measure_cpu_mhz());
        return;
    }
    uint32_t id = 0u;
    if (argc < 3u || !parse_u32(argv[2], &id) || id >= 128u) {
        acm_err("invalid pmgr id");
        return;
    }
    if (eq_ci(argv[1], "ps")) {
        if (argc < 4u)
            acm_printf("ps[%u] = 0x%08x\r\n",
                       id,
                       mmio_read32(PMGR_BASE + PMGR_PS_OFFSET + (uintptr_t)id * 4u));
        else if (eq_ci(argv[3], "on"))
            acm_crlf(pmgr_ps_enable(id) ? "ok" : "timeout");
        else if (eq_ci(argv[3], "reset")) {
            uint32_t us = 10u;
            if (argc >= 5u && !parse_u32(argv[4], &us)) {
                acm_err("invalid us");
                return;
            }
            pmgr_ps_reset(id, us);
            acm_crlf("ok");
        } else
            acm_err("on|reset");
    } else if (eq_ci(argv[1], "clk")) {
        if (argc < 4u)
            acm_printf("clk[%u] = 0x%08x\r\n",
                       id,
                       mmio_read32(PMGR_BASE + PMGR_CLK_OFFSET + (uintptr_t)id * 4u));
        else if (eq_ci(argv[3], "on"))
            acm_crlf(pmgr_clk_ensure_enabled(id) ? "ok" : "timeout");
        else if (eq_ci(argv[3], "div") && argc >= 5u) {
            uint32_t d = 0u;
            if (!parse_u32(argv[4], &d)) {
                acm_err("invalid div");
                return;
            }
            acm_crlf(pmgr_clk_set_div(id, d) ? "ok" : "timeout");
        } else
            acm_err("on|div <n>");
    } else {
        acm_err("pmgr ps|clk|pll3|mhz");
    }
}

static void cmd_file_op(const char *op, uint32_t argc, char *const argv[])
{
    if (argc < 2u) {
        acm_err("missing path");
        return;
    }
    fs_file_t f;
    if (!io_fs_open(&f, argv[1])) {
        acm_err("cannot open file");
        return;
    }
    defer io_fs_close(&f);

    if (eq_ci(op, "fsha1")) {
        acm_sha1_t ctx;
        sha1_init(&ctx);
        for (uint64_t rem = f.size; rem > 0ull;) {
            uint32_t got = 0u,
                     want = (rem > sizeof(g_io_buf)) ? (uint32_t)sizeof(g_io_buf) : (uint32_t)rem;
            if (!io_fs_read(&f, g_io_buf, want, &got) || got == 0u) {
                acm_err("read failed");
                return;
            }
            sha1_update(&ctx, g_io_buf, got);
            rem -= got;
            usb_poll();
        }
        uint8_t d[20];
        sha1_final(&ctx, d);
        acm_print_sha1(d);
        acm_printf("  %s (%llu B)\r\n", argv[1], (unsigned long long)f.size);
        return;
    }

    if (eq_ci(op, "fload")) {
        uint32_t addr = 0u;
        if (argc < 3u || !parse_u32(argv[2], &addr) || f.size == 0ull || f.size > ACM_MAX_XFER ||
            !dram_writable(addr, (uint32_t)f.size)) {
            acm_err("invalid dest/size");
            return;
        }
        uint8_t *dst = (uint8_t *)(uintptr_t)addr;
        for (uint32_t rem = (uint32_t)f.size; rem > 0u;) {
            uint32_t got = 0u, want = (rem > 65536u) ? 65536u : rem;
            if (!io_fs_read(&f, dst, want, &got) || got == 0u) {
                acm_err("read failed");
                return;
            }
            dst += got;
            rem -= got;
            usb_poll();
        }
        acm_printf("loaded %llu B -> 0x%08x\r\n", (unsigned long long)f.size, addr);
        return;
    }

    bool is_hd = eq_ci(op, "fhd"), is_get = eq_ci(op, "fget");
    uint64_t off = 0ull, lim = f.size;
    if ((is_hd || is_get) && argc >= 3u && !parse_u64(argv[2], &off)) {
        acm_err("invalid off");
        return;
    }
    if (off > f.size || !io_fs_seek(&f, off)) {
        acm_err("seek failed");
        return;
    }
    lim = f.size - off;
    if (is_hd && lim > 256ull)
        lim = 256ull;
    if ((is_hd || is_get) && argc >= 4u) {
        uint32_t req = 0u;
        if (!parse_u32(argv[3], &req)) {
            acm_err("invalid len");
            return;
        }
        lim = ((uint64_t)req < (f.size - off)) ? (uint64_t)req : (f.size - off);
    } else if (!is_hd && !is_get && argc >= 3u) {
        uint32_t req = 0u;
        if (!parse_u32(argv[2], &req)) {
            acm_err("invalid max");
            return;
        }
        if ((uint64_t)req < lim)
            lim = (uint64_t)req;
    }
    if (is_hd && lim > ACM_MAX_DUMP)
        lim = ACM_MAX_DUMP;
    if (is_get) {
        if (lim > ACM_MAX_XFER) {
            acm_err("slice > 64 MiB");
            return;
        }
        acm_printf("DATA %llu\r\n", (unsigned long long)lim);
    }
    for (uint64_t done = 0ull; done < lim;) {
        uint32_t cap = is_hd ? 256u : (uint32_t)sizeof(g_io_buf);
        uint32_t want = ((lim - done) > cap) ? cap : (uint32_t)(lim - done), got = 0u;
        if (!io_fs_read(&f, g_io_buf, want, &got) || got == 0u)
            break;
        if (is_hd)
            acm_hexdump(g_io_buf, got, off + done);
        else if (!acm_write_all(g_io_buf, got))
            break;
        done += got;
    }
    if (!is_hd && !is_get)
        acm_puts("\r\n");
}

static void acm_boot_fail_show(const char *err)
{
    g_acm.con_open = true;
    g_acm.screen_owned = true;
    g_acm.cancel_autoboot = true;
    io_set_color(0xffff'0000u, 0xff00'0000u);
    io_clear();
    printf("Boot error: %s\n\n", (err != nullptr) ? err : "boot failed");
    io_set_color(0xffe5'e5e5u, 0xff00'0000u);
    puts("\x1b[90m(Power: menu)\x1b[0m");
}

static void cmd_boot_or_exec(const char *cmd, uint32_t argc, char *const argv[])
{
    if (eq_ci(cmd, "entries")) {
        loader_cfg_t cfg;
        uint32_t cnt = 0u, def = 0u;
        config_load_all(&cfg, g_entries, MAX_BOOT_ENTRIES, &cnt, &def);
        acm_printf("default=\"%s\" timeout=%u editor=%u\r\n",
                   cfg.default_id,
                   cfg.timeout_sec,
                   cfg.editor ? 1u : 0u);
        for (uint32_t i = 0u; i < cnt; i++)
            acm_printf("%c [%u] %-14s type=%u \"%s\" %s\r\n",
                       (i == def) ? '*' : ' ',
                       i,
                       g_entries[i].id,
                       (uint32_t)g_entries[i].type,
                       g_entries[i].title,
                       g_entries[i].kernel);
        return;
    }
    if (eq_ci(cmd, "boot")) {
        if (argc < 2u) {
            acm_err("boot <idx|id>");
            return;
        }
        loader_cfg_t cfg;
        uint32_t cnt = 0u, def = 0u, idx = 0u;
        config_load_all(&cfg, g_entries, MAX_BOOT_ENTRIES, &cnt, &def);
        if (!parse_u32(argv[1], &idx) || idx >= cnt) {
            idx = cnt;
            for (uint32_t i = 0u; i < cnt; i++)
                if (eq_ci(g_entries[i].id, argv[1]) || eq_ci(g_entries[i].title, argv[1])) {
                    idx = i;
                    break;
                }
        }
        if (idx >= cnt) {
            acm_err("entry not found");
            return;
        }
        boot_type_t t = g_entries[idx].type;
        if (t == BOOT_TYPE_DFU) {
            g_acm.pending = ACM_PEND_DFU;
            return;
        }
        if (t == BOOT_TYPE_RECOVERY) {
            g_acm.pending = ACM_PEND_RECOVERY;
            return;
        }
        if (t == BOOT_TYPE_REBOOT) {
            g_acm.pending = ACM_PEND_REBOOT;
            return;
        }
        const char *err = nullptr;
        timer_delay_us(20'000u);
        acm_stop();
        io_console_reset();
        bool ok = boot_execute_nowait(&g_entries[idx], &err);
        acm_start();
        if (!ok)
            acm_boot_fail_show(err);
        else
            g_acm.need_menu_redraw = true;
        return;
    }
    if (eq_ci(cmd, "bootxnu") && argc >= 2u) {
        const char *err = nullptr;
        timer_delay_us(20'000u);
        acm_stop();
        io_console_reset();
        bool ok = boot_xnu_from_fs(
            argv[1], (argc >= 3u) ? argv[2] : nullptr, (argc >= 4u) ? argv[3] : nullptr, &err);
        acm_start();
        if (!ok)
            acm_boot_fail_show(err);
        else
            g_acm.need_menu_redraw = true;
        return;
    }
    if (eq_ci(cmd, "exec") && argc >= 3u) {
        uint32_t la = 0u, ea = 0u;
        if (!parse_u32(argv[2], &la) || (argc >= 4u && !parse_u32(argv[3], &ea))) {
            acm_err("invalid addr");
            return;
        }
        boot_entry_t ent = {.load_addr = la,
                            .entry_addr = ea,
                            .type = BOOT_TYPE_RAW,
                            .has_load_addr = true,
                            .has_entry_addr = (argc >= 4u),
                            .quiesce_display = true};
        strlcpy(ent.kernel, argv[1], (uint32_t)sizeof(ent.kernel));
        const char *err = nullptr;
        timer_delay_us(20'000u);
        acm_stop();
        io_console_reset();
        bool ok = boot_execute_nowait(&ent, &err);
        acm_start();
        if (!ok)
            acm_boot_fail_show(err);
        else
            g_acm.need_menu_redraw = true;
        return;
    }
    if (eq_ci(cmd, "go") && argc >= 3u) {
        uint32_t addr = 0u, len = 0u, dst = 0u, ent = 0u, a0 = 0u, a1 = 0u, a2 = 0u;
        if (!parse_u32(argv[1], &addr) || !parse_u32(argv[2], &len) || len == 0u) {
            acm_err("invalid args");
            return;
        }
        dst = ent = addr;
        if ((argc >= 4u && !parse_u32(argv[3], &dst)) ||
            (argc >= 5u && !parse_u32(argv[4], &ent)) || (argc >= 6u && !parse_u32(argv[5], &a0)) ||
            (argc >= 7u && !parse_u32(argv[6], &a1)) || (argc >= 8u && !parse_u32(argv[7], &a2))) {
            acm_err("invalid args");
            return;
        }
        uint32_t tramp = 0u;
        if (!exec_in_dram(addr, len) || !exec_in_dram(dst, len) ||
            exec_ranges_overlap(dst, len, (uint32_t)VRAM_BASE, RESERVED_TOP_SIZE) ||
            !exec_in_dram(ent & ~1u, (ent & 1u) ? 2u : 4u) ||
            (((ent & 1u) == 0u) && ((ent & 3u) != 0u)) ||
            !exec_pick_trampoline(dst, len, addr, len, &tramp)) {
            acm_err("unsafe DRAM range or no trampoline");
            return;
        }
        acm_printf("jumping -> 0x%08x\r\n", ent);
        timer_delay_us(20'000u);
        acm_stop();
        io_set_backlight(false, 0u);
        display_quiesce();
        exec_params_t p = {.dst = dst,
                           .src = addr,
                           .len = len,
                           .entry = ent,
                           .arg0 = a0,
                           .arg1 = a1,
                           .arg2 = a2,
                           .flags = EXEC_FLAG_DISABLE_CACHES};
        exec_jump_relocated(&p, tramp);
    }
    acm_err("invalid boot/exec args");
}

static void acm_exec_single(char *line)
{
    char *argv[16];
    uint32_t argc = 0u;
    for (char *p = line; *p != '\0' && argc < countof(argv);) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0' || *p == '#')
            break;
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            argv[argc++] = p;
            while (*p != '\0' && *p != q)
                p++;
            if (*p == q)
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
        return;

    const char *c = argv[0];
    bool b = false;
    if (eq_ci(c, "help") || eq_ci(c, "?"))
        cmd_help((argc >= 2u) ? argv[1] : nullptr);
    else if (eq_ci(c, "clear") || eq_ci(c, "cls"))
        acm_puts("\x1b[2J\x1b[H");
    else if (eq_ci(c, "echo")) {
        if (argc == 2u && parse_bool(argv[1], &b))
            g_acm.echo = b;
        else {
            for (uint32_t i = 1u; i < argc; i++) {
                if (i > 1u)
                    acm_puts(" ");
                acm_puts(argv[i]);
            }
            acm_puts("\r\n");
        }
    } else if (eq_ci(c, "prompt") && argc >= 2u && parse_bool(argv[1], &b))
        g_acm.prompt = b;
    else if (eq_ci(c, "info"))
        cmd_info();
    else if (eq_ci(c, "uptime"))
        acm_printf("%llu ms (%llu ticks)\r\n",
                   (unsigned long long)io_uptime_ms(),
                   (unsigned long long)io_ticks());
    else if (eq_ci(c, "btns"))
        acm_printf("power=%u vol_up=%u vol_down=%u mask=0x%x\r\n",
                   btn_pressed(BTN_POWER) ? 1u : 0u,
                   btn_pressed(BTN_VOL_UP) ? 1u : 0u,
                   btn_pressed(BTN_VOL_DOWN) ? 1u : 0u,
                   btn_mask());
    else if (eq_ci(c, "menu"))
        acm_close_screen();
    else if (eq_ci(c, "exit") || eq_ci(c, "quit")) {
        g_acm.shell_open = false;
        acm_crlf("bye (press Enter to reopen)");
    } else if (eq_ci(c, "reboot") || eq_ci(c, "reset"))
        g_acm.pending = ACM_PEND_REBOOT;
    else if (eq_ci(c, "dfu"))
        g_acm.pending = ACM_PEND_DFU;
    else if (eq_ci(c, "recovery"))
        g_acm.pending = ACM_PEND_RECOVERY;
    else if (eq_ci(c, "bl")) {
        uint32_t lvl = 0u;
        if (argc < 2u)
            acm_printf("bl: %s %u/%u\r\n",
                       io_backlight_on() ? "on" : "off",
                       (uint32_t)io_backlight_level(),
                       (uint32_t)IO_BL_LEVEL_MAX);
        else if (eq_ci(argv[1], "off"))
            io_set_backlight(false, 0u);
        else if (eq_ci(argv[1], "on"))
            io_set_backlight(true, io_backlight_level() ? io_backlight_level() : IO_BL_LEVEL_MAX);
        else if (parse_u32(argv[1], &lvl) && lvl <= IO_BL_LEVEL_MAX)
            io_set_backlight(lvl > 0u, (uint16_t)lvl);
        else
            acm_err("on|off|0..2047");
    } else if (eq_ci(c, "bg")) {
        uint32_t r = 0u, g = 0u, bl = 0u, argb = 0u;
        if (argc == 4u && parse_u32(argv[1], &r) && parse_u32(argv[2], &g) &&
            parse_u32(argv[3], &bl) && r <= 255u && g <= 255u && bl <= 255u) {
            g_acm.con_open = false;
            g_acm.screen_owned = true;
            display_clear(0xff00'0000u | (r << 16) | (g << 8) | bl);
        } else if (argc == 2u && parse_u32(argv[1], &argb)) {
            g_acm.con_open = false;
            g_acm.screen_owned = true;
            display_clear(argb);
        } else
            acm_err("bg <r g b|argb>");
    } else if (eq_ci(c, "rect")) {
        uint32_t x = 0u, y = 0u, w = 0u, h = 0u, argb = 0u;
        if (argc >= 6u && parse_u32(argv[1], &x) && parse_u32(argv[2], &y) &&
            parse_u32(argv[3], &w) && parse_u32(argv[4], &h) && parse_u32(argv[5], &argb)) {
            g_acm.con_open = false;
            g_acm.screen_owned = true;
            display_fill_rect(x, y, w, h, argb);
        } else
            acm_err("rect <x y w h argb>");
    } else if (eq_ci(c, "splash") && argc >= 2u) {
        int32_t rot = (argc < 3u || eq_ci(argv[2], "90"))                ? 90
                      : eq_ci(argv[2], "0")                              ? 0
                      : (eq_ci(argv[2], "-90") || eq_ci(argv[2], "270")) ? -90
                                                                         : 1;
        uint32_t bg = 0xff00'0000u;
        fs_file_t f;
        if (rot == 1 || (argc >= 4u && !parse_u32(argv[3], &bg)) || !io_fs_open(&f, argv[1])) {
            acm_err("invalid splash args/file");
            return;
        }
        defer io_fs_close(&f);
        if (f.size == 0ull || f.size > 0xffff'ffffull) {
            acm_err("invalid splash size");
            return;
        }
        if (!display_draw_splash(acm_splash_read, &f, (uint32_t)f.size, bg, rot)) {
            acm_err("invalid iBootIm");
            return;
        }
        g_acm.con_open = false;
        g_acm.screen_owned = true;
    } else if (eq_ci(c, "con")) {
        if (argc == 1u) {
            acm_printf("console: %s\r\n", g_acm.con_open ? "open" : "closed");
        } else if (argc == 2u &&
                   (eq_ci(argv[1], "show") || eq_ci(argv[1], "open") || eq_ci(argv[1], "on"))) {
            acm_open_console();
        } else if (argc == 2u &&
                   (eq_ci(argv[1], "hide") || eq_ci(argv[1], "close") || eq_ci(argv[1], "off"))) {
            acm_close_screen();
        } else if (argc == 2u && eq_ci(argv[1], "clear")) {
            if (!g_acm.screen_owned)
                acm_open_console();
            else
                io_clear();
        } else if (argc == 4u && eq_ci(argv[1], "color")) {
            uint32_t fg = 0u, bg = 0u;
            if (parse_u32(argv[2], &fg) && parse_u32(argv[3], &bg))
                io_set_color(fg, bg);
            else
                acm_err("con color <fg> <bg>");
        } else {
            if (!g_acm.screen_owned)
                acm_open_console();
            for (uint32_t i = 1u; i < argc; i++) {
                if (i > 1u)
                    putc_raw(' ');
                for (const char *s = argv[i]; *s != '\0'; s++)
                    putc_raw(*s);
            }
            putc('\n');
        }
    } else if (eq_ci(c, "conclear")) {
        if (!g_acm.screen_owned)
            acm_open_console();
        else
            io_clear();
    } else if (eq_ci(c, "panel")) {
        display_panel_info_t pi;
        if (!display_get_panel_info(&pi)) {
            acm_err("unavailable");
            return;
        }
        acm_printf("id=0x%08x def=0x%08x bl_cal=%u pitch=0x%x\r\n",
                   pi.panel_id,
                   pi.default_color,
                   pi.backlight_cal,
                   pi.dot_pitch);
    } else if (eq_ci(c, "md"))
        cmd_md(argc, argv);
    else if (eq_ci(c, "mr8"))
        cmd_mrw(8u, false, argc, argv);
    else if (eq_ci(c, "mr16"))
        cmd_mrw(16u, false, argc, argv);
    else if (eq_ci(c, "mr32"))
        cmd_mrw(32u, false, argc, argv);
    else if (eq_ci(c, "mw8"))
        cmd_mrw(8u, true, argc, argv);
    else if (eq_ci(c, "mw16"))
        cmd_mrw(16u, true, argc, argv);
    else if (eq_ci(c, "mw32"))
        cmd_mrw(32u, true, argc, argv);
    else if (eq_ci(c, "memset") && argc >= 4u) {
        uint32_t a = 0u, v = 0u, n = 0u;
        if (parse_u32(argv[1], &a) && parse_u32(argv[2], &v) && parse_u32(argv[3], &n) &&
            v <= 0xffu && dram_writable(a, n))
            memset_explicit((void *)(uintptr_t)a, (int)v, n);
        else
            acm_err("invalid writable DRAM range");
    } else if (eq_ci(c, "memcpy") && argc >= 4u) {
        uint32_t d = 0u, s = 0u, n = 0u;
        if (parse_u32(argv[1], &d) && parse_u32(argv[2], &s) && parse_u32(argv[3], &n) &&
            exec_in_dram(s, n) && dram_writable(d, n))
            memmove((void *)(uintptr_t)d, (const void *)(uintptr_t)s, n);
        else
            acm_err("invalid DRAM range");
    } else if (eq_ci(c, "memcmp") && argc >= 4u) {
        uint32_t a = 0u, d = 0u, n = 0u;
        if (parse_u32(argv[1], &a) && parse_u32(argv[2], &d) && parse_u32(argv[3], &n) &&
            exec_in_dram(a, n) && exec_in_dram(d, n))
            acm_printf("%d\r\n", memcmp((const void *)(uintptr_t)a, (const void *)(uintptr_t)d, n));
        else
            acm_err("invalid DRAM range");
    } else if (eq_ci(c, "sha1") && argc >= 3u) {
        uint32_t a = 0u, n = 0u;
        if (parse_u32(argv[1], &a) && parse_u32(argv[2], &n) && exec_in_dram(a, n)) {
            acm_sha1_t ctx;
            uint8_t dg[20];
            sha1_init(&ctx);
            sha1_update(&ctx, (const void *)(uintptr_t)a, n);
            sha1_final(&ctx, dg);
            acm_print_sha1(dg);
            acm_puts("\r\n");
        } else
            acm_err("invalid DRAM range");
    } else if (eq_ci(c, "mget") && argc >= 3u) {
        uint32_t a = 0u, n = 0u;
        if (parse_u32(argv[1], &a) && parse_u32(argv[2], &n) && exec_in_dram(a, n)) {
            acm_printf("DATA %u\r\n", n);
            acm_write_all((const void *)(uintptr_t)a, n);
        } else
            acm_err("invalid DRAM range");
    } else if (eq_ci(c, "mput") && argc >= 3u) {
        uint32_t a = 0u, n = 0u;
        if (parse_u32(argv[1], &a) && parse_u32(argv[2], &n) && dram_writable(a, n)) {
            g_acm.raw_rx_addr = a;
            g_acm.raw_rx_len = n;
            g_acm.raw_rx_got = 0u;
            g_acm.raw_rx_done = false;
            g_acm.raw_rx_active = true;
            acm_printf("READY %u\r\n", n);
            if (g_acm.ignore_next_lf) {
                if (g_acm.rx_tail != g_acm.rx_head && g_acm_rx_ring[g_acm.rx_tail] == '\n')
                    g_acm.rx_tail = (g_acm.rx_tail + 1u) % ACM_RX_RING_CAP;
                g_acm.ignore_next_lf = false;
            }
        } else
            acm_err("invalid writable DRAM range");
    } else if (eq_ci(c, "i2c"))
        cmd_i2c(argc, argv);
    else if (eq_ci(c, "gpio"))
        cmd_gpio(argc, argv);
    else if (eq_ci(c, "pmgr"))
        cmd_pmgr(argc, argv);
    else if (eq_ci(c, "fsinfo")) {
        fs_info_t fi;
        if (!io_fs_info(&fi)) {
            acm_err("not mounted");
            return;
        }
        acm_printf(
            "vol=\"%s\" part=%llu B blk=%u pg=%u vbs=%u idx=%u open=%u aes=%u nand=0x%08x\r\n",
            fi.volume_name,
            (unsigned long long)fi.part_size,
            fi.block_size,
            fi.page_size,
            fi.data_vbs,
            fi.idx_pages,
            fi.open_vbs,
            fi.aes_mode,
            fs_nand_readid());
    } else if (eq_ci(c, "ls")) {
        fs_dir_t dir;
        if (!io_fs_dir_open(&dir, (argc >= 2u) ? argv[1] : "/")) {
            acm_err("open failed");
            return;
        }
        uint32_t n = 0u;
        for (fs_dir_entry_t e; io_fs_dir_next(&dir, &e); n++)
            acm_printf("%c %06o %8u %10llu  %s\r\n",
                       (e.type == FS_TYPE_DIR)       ? 'd'
                       : (e.type == FS_TYPE_SYMLINK) ? 'l'
                                                     : '-',
                       e.mode,
                       e.file_id,
                       (unsigned long long)e.size,
                       e.name);
        acm_printf("(%u entries)\r\n", n);
    } else if ((eq_ci(c, "stat") || eq_ci(c, "lstat")) && argc >= 2u) {
        fs_stat_t st;
        if (!(eq_ci(c, "stat") ? io_fs_stat(argv[1], &st) : io_fs_lstat(argv[1], &st))) {
            acm_err("not found");
            return;
        }
        acm_printf("type=%u id=%u mode=%06o size=%llu val=%u\r\n",
                   (uint32_t)st.type,
                   st.file_id,
                   (uint32_t)st.mode,
                   (unsigned long long)st.size,
                   st.valence);
    } else if (eq_ci(c, "readlink") && argc >= 2u) {
        char tgt[256];
        uint32_t tl = 0u;
        if (io_fs_readlink(argv[1], tgt, (uint32_t)sizeof(tgt), &tl))
            acm_crlf(tgt);
        else
            acm_err("not a symlink");
    } else if (eq_ci(c, "cat") || eq_ci(c, "fhd") || eq_ci(c, "fget") || eq_ci(c, "fsha1") ||
               eq_ci(c, "fload")) {
        cmd_file_op(c, argc, argv);
    } else if (eq_ci(c, "syscfg")) {
        if (!io_fs_ready()) {
            acm_err("not mounted");
            return;
        }
        if (argc < 2u) {
            fs_syscfg_diag_t d;
            fs_syscfg_get_diag(&d);
            acm_printf("keys=%u uniq_blk=%u sz=%u magic=0x%08x bbt=%u ok=%u blank=%u err=%u\r\n",
                       fs_syscfg_key_count(),
                       d.uniq_blk,
                       d.uniq_flash_sz,
                       d.uniq_magic,
                       d.bbt_blk,
                       d.cnt_ok,
                       d.cnt_blank,
                       d.cnt_err);
        } else if (strlen(argv[1]) == 4u) {
            const char *t = argv[1];
            uint32_t tag = ((uint32_t)(uint8_t)t[0] << 24) | ((uint32_t)(uint8_t)t[1] << 16) |
                           ((uint32_t)(uint8_t)t[2] << 8) | (uint32_t)(uint8_t)t[3];
            const void *dp = nullptr;
            uint32_t sz = 0u;
            if (!fs_syscfg_find(tag, &dp, &sz) || dp == nullptr) {
                acm_err("not found");
                return;
            }
            acm_printf("%s (%u B):\r\n", t, sz);
            acm_hexdump(dp, sz, 0ull);
        } else
            acm_err("tag must be 4 chars");
    } else if (eq_ci(c, "entries") || eq_ci(c, "boot") || eq_ci(c, "bootxnu") || eq_ci(c, "exec") ||
               eq_ci(c, "go")) {
        cmd_boot_or_exec(c, argc, argv);
    } else if (eq_ci(c, "dtcheck") && argc >= 3u) {
        uint32_t a = 0u, n = 0u;
        dt_tree_t dt;
        if (!parse_u32(argv[1], &a) || !parse_u32(argv[2], &n) || !exec_in_dram(a, n)) {
            acm_err("invalid args");
            return;
        }
        acm_printf("dt: %s (%u B)\r\n",
                   dt_init(&dt, (void *)(uintptr_t)a, n, n) ? "valid" : "invalid",
                   dt.size);
    } else if (eq_ci(c, "machoinfo") && argc >= 3u) {
        uint32_t a = 0u, n = 0u;
        if (!parse_u32(argv[1], &a) || !parse_u32(argv[2], &n) || n < 28u || !exec_in_dram(a, n)) {
            acm_err("invalid args");
            return;
        }
        const uint8_t *p = (const uint8_t *)(uintptr_t)a;
        if (le32(p) != 0xfeed'faceu) {
            acm_err("not MH_MAGIC_32");
            return;
        }
        uint32_t ncmds = le32(p + 16u), sc = le32(p + 20u);
        acm_printf(
            "cpu=%u type=%u ncmds=%u sizeofcmds=%u\r\n", le32(p + 4u), le32(p + 12u), ncmds, sc);
        if (28u + sc > n) {
            acm_err("truncated");
            return;
        }
        for (uint32_t i = 0u, off = 28u; i < ncmds && off + 8u <= 28u + sc; i++) {
            uint32_t cmd = le32(p + off), csz = le32(p + off + 4u);
            if (csz < 8u || csz > 28u + sc - off)
                break;
            if (cmd == 1u && csz >= 56u) {
                char nm[17] = {};
                memcpy(nm, p + off + 8u, 16u);
                acm_printf("  %-16s vm=%08x vmsz=%08x off=%08x fsz=%08x\r\n",
                           nm,
                           le32(p + off + 24u),
                           le32(p + off + 28u),
                           le32(p + off + 32u),
                           le32(p + off + 36u));
            } else if (cmd == 5u && csz >= 80u)
                acm_printf("  entry pc=%08x\r\n", le32(p + off + 76u));
            off += csz;
        }
    } else
        acm_printf("unknown: %s (try 'help')\r\n", c);
}

static void acm_exec_line(const char *raw)
{
    char buf[ACM_LINE_CAP];
    strlcpy(buf, raw, (uint32_t)sizeof(buf));
    for (char *cur = buf; cur != nullptr && *cur != '\0' && g_acm.pending == ACM_PEND_NONE &&
                          !g_acm.raw_rx_active && g_acm.shell_open;) {
        char *semi = cur, q = '\0';
        while (*semi != '\0' && (q != '\0' || *semi != ';')) {
            if (q == '\0' && (*semi == '"' || *semi == '\''))
                q = *semi;
            else if (q != '\0' && *semi == q)
                q = '\0';
            semi++;
        }
        if (*semi == ';')
            *semi++ = '\0';
        else
            semi = nullptr;
        acm_exec_single(cur);
        cur = semi;
    }
}

static void acm_tx_move(uint32_t n, char dir)
{
    if (!g_acm.echo || n == 0u)
        return;
    if (dir == 'D' && n == 1u) {
        acm_write_all("\b", 1u);
        return;
    }
    char seq[16] = {'\x1b', '['}, rev[10];
    uint32_t d = 0u, pos = 2u;
    do {
        rev[d++] = (char)('0' + (n % 10u));
        n /= 10u;
    } while (n != 0u);
    while (d > 0u)
        seq[pos++] = rev[--d];
    seq[pos++] = dir;
    acm_write_all(seq, pos);
}

static void acm_move_cursor(uint32_t target)
{
    if (target < g_acm.line_pos)
        acm_tx_move(g_acm.line_pos - target, 'D');
    else if (target > g_acm.line_pos)
        acm_tx_move(target - g_acm.line_pos, 'C');
    g_acm.line_pos = target;
}

static void acm_redraw_tail(uint32_t start, bool clear_eol)
{
    if (!g_acm.echo)
        return;
    if (g_acm.line_len > start)
        acm_write_all(g_acm.line + start, g_acm.line_len - start);
    if (clear_eol)
        acm_write_all("\x1b[K", 3u);
    if (g_acm.line_len > g_acm.line_pos)
        acm_tx_move(g_acm.line_len - g_acm.line_pos, 'D');
}

static void acm_delete_span(uint32_t from, uint32_t to)
{
    if (from >= to || to > g_acm.line_len)
        return;
    acm_move_cursor(from);
    if (!g_acm.shell_open || from >= to || to > g_acm.line_len)
        return;
    memmove(g_acm.line + from, g_acm.line + to, g_acm.line_len - to);
    g_acm.line_len -= (to - from);
    acm_redraw_tail(from, true);
}

static void acm_replace_line(const char *s)
{
    acm_move_cursor(0u);
    strlcpy(g_acm.line, s, ACM_LINE_CAP);
    g_acm.line_len = g_acm.line_pos = (uint32_t)strlen(g_acm.line);
    if (g_acm.echo) {
        if (g_acm.line_len > 0u)
            acm_write_all(g_acm.line, g_acm.line_len);
        acm_write_all("\x1b[K", 3u);
    }
}

static void acm_hist_step(bool up)
{
    if (up) {
        if (g_acm.hist_count == 0u)
            return;
        if (g_acm.hist_pos + 1 < (int32_t)g_acm.hist_count)
            g_acm.hist_pos++;
    } else {
        if (g_acm.hist_pos < 0)
            return;
        if (g_acm.hist_pos == 0) {
            g_acm.hist_pos = -1;
            acm_replace_line("");
            return;
        }
        g_acm.hist_pos--;
    }
    uint32_t idx = (g_acm.hist_write + ACM_HIST_CAP - 1u - (uint32_t)g_acm.hist_pos) % ACM_HIST_CAP;
    acm_replace_line(g_acm.hist[idx]);
}

static void acm_handle_csi(uint8_t c, uint32_t param)
{
    switch (c) {
    case 'A':
        acm_hist_step(true);
        break;
    case 'B':
        acm_hist_step(false);
        break;
    case 'C':
        if (g_acm.line_pos < g_acm.line_len) {
            if (g_acm.echo)
                usb_serial_write(&g_acm.line[g_acm.line_pos], 1u);
            g_acm.line_pos++;
        }
        break;
    case 'D':
        if (g_acm.line_pos > 0u)
            acm_move_cursor(g_acm.line_pos - 1u);
        break;
    case 'H':
        acm_move_cursor(0u);
        break;
    case 'F':
        acm_move_cursor(g_acm.line_len);
        break;
    case '~':
        if (param == 1u || param == 7u)
            acm_move_cursor(0u);
        else if (param == 4u || param == 8u)
            acm_move_cursor(g_acm.line_len);
        else if (param == 3u && g_acm.line_pos < g_acm.line_len)
            acm_delete_span(g_acm.line_pos, g_acm.line_pos + 1u);
        break;
    default:
        break;
    }
}

static void acm_reset_line()
{
    g_acm.line_len = g_acm.line_pos = 0u;
    g_acm.esc_state = g_acm.esc_param = 0u;
    g_acm.hist_pos = -1;
}

static void acm_cb_state(bool active, [[maybe_unused]] void *ctx)
{
    acm_reset_line();
    g_acm.rx_head = g_acm.rx_tail = 0u;
    g_acm.raw_rx_active = g_acm.raw_rx_done = false;
    g_acm.line_ready = g_acm.cancel_line = g_acm.clear_redraw = g_acm.eof_exit = false;
    g_acm.ignore_next_lf = false;
    g_acm.reopen_shell = false;
    g_acm.shell_open = active;
    g_acm.dtr_banner = active;
}

static void acm_process_rx_byte(uint8_t c)
{
    bool was_ignore_lf = g_acm.ignore_next_lf;
    g_acm.ignore_next_lf = false;
    if (was_ignore_lf && c == '\n')
        return;
    if (!g_acm.shell_open) {
        if (c == '\r' || c == '\n')
            g_acm.reopen_shell = true;
        return;
    }
    if (g_acm.esc_state == 1u) {
        if (c == '[') {
            g_acm.esc_state = 2u;
            g_acm.esc_param = 0u;
        } else if (c == 'O') {
            g_acm.esc_state = 3u;
        } else {
            g_acm.esc_state = 0u;
        }
        return;
    }
    if (g_acm.esc_state == 2u) {
        if (c >= '0' && c <= '9') {
            if (g_acm.esc_param < 1000u)
                g_acm.esc_param = g_acm.esc_param * 10u + (uint32_t)(c - '0');
        } else if (c == ';' || c == '?') {
            // skip modifiers / private prefix
        } else if (c >= 0x40u && c <= 0x7eu) {
            uint32_t param = g_acm.esc_param;
            g_acm.esc_state = g_acm.esc_param = 0u;
            acm_handle_csi(c, param);
        } else {
            g_acm.esc_state = g_acm.esc_param = 0u;
        }
        return;
    }
    if (g_acm.esc_state == 3u) {
        g_acm.esc_state = 0u;
        if (c == 'A' || c == 'B' || c == 'C' || c == 'D' || c == 'H' || c == 'F')
            acm_handle_csi(c, 0u);
        return;
    }

    if (c == 0x1bu) {
        g_acm.esc_state = 1u;
    } else if (c == 0x01u) {
        acm_move_cursor(0u);
    } else if (c == 0x05u) {
        acm_move_cursor(g_acm.line_len);
    } else if (c == 0x03u) {
        acm_reset_line();
        g_acm.cancel_line = true;
    } else if (c == 0x04u) {
        if (g_acm.line_len == 0u) {
            acm_reset_line();
            g_acm.eof_exit = true;
        } else if (g_acm.line_pos < g_acm.line_len) {
            acm_delete_span(g_acm.line_pos, g_acm.line_pos + 1u);
        }
    } else if (c == 0x0bu) {
        if (g_acm.line_pos < g_acm.line_len) {
            g_acm.line_len = g_acm.line_pos;
            if (g_acm.echo)
                usb_serial_write("\x1b[K", 3u);
        }
    } else if (c == 0x0cu) {
        g_acm.clear_redraw = true;
    } else if (c == 0x15u) {
        if (g_acm.line_pos > 0u)
            acm_delete_span(0u, g_acm.line_pos);
    } else if (c == 0x17u) {
        uint32_t dst = g_acm.line_pos;
        while (dst > 0u && g_acm.line[dst - 1u] == ' ')
            dst--;
        while (dst > 0u && g_acm.line[dst - 1u] != ' ')
            dst--;
        if (dst < g_acm.line_pos)
            acm_delete_span(dst, g_acm.line_pos);
    } else if (c == '\r' || c == '\n') {
        g_acm.ignore_next_lf = (c == '\r');
        if (g_acm.line_ready)
            return;
        g_acm.line[g_acm.line_len] = '\0';
        strlcpy(g_acm.exec_line, g_acm.line, ACM_LINE_CAP);
        acm_reset_line();
        g_acm.line_ready = true;
    } else if (c == '\b' || c == 0x7fu) {
        if (g_acm.line_pos > 0u)
            acm_delete_span(g_acm.line_pos - 1u, g_acm.line_pos);
    } else if (c >= 0x20u && c <= 0x7eu && g_acm.line_len + 1u < ACM_LINE_CAP) {
        if (g_acm.line_pos == g_acm.line_len) {
            g_acm.line[g_acm.line_len++] = (char)c;
            g_acm.line_pos++;
            if (g_acm.echo)
                usb_serial_write(&c, 1u);
        } else {
            uint32_t pos = g_acm.line_pos;
            memmove(g_acm.line + pos + 1u, g_acm.line + pos, g_acm.line_len - pos);
            g_acm.line[pos] = (char)c;
            g_acm.line_len++;
            g_acm.line_pos++;
            acm_redraw_tail(pos, false);
        }
    }
}

static void acm_cb_rx(const uint8_t *data, uint32_t len, [[maybe_unused]] void *ctx)
{
    uint32_t i = 0u;
    if (g_acm.raw_rx_active && g_acm.rx_head == g_acm.rx_tail) {
        if (g_acm.ignore_next_lf && len > 0u) {
            g_acm.ignore_next_lf = false;
            if (data[0] == '\n')
                i = 1u;
        }
        uint32_t avail = len - i;
        uint32_t rem = g_acm.raw_rx_len - g_acm.raw_rx_got;
        uint32_t take = (avail < rem) ? avail : rem;
        if (take > 0u) {
            memcpy((void *)(uintptr_t)(g_acm.raw_rx_addr + g_acm.raw_rx_got), data + i, take);
            g_acm.raw_rx_got += take;
            i += take;
        }
        if (g_acm.raw_rx_got >= g_acm.raw_rx_len) {
            g_acm.raw_rx_active = false;
            g_acm.raw_rx_done = true;
        }
    }
    for (; i < len; i++) {
        uint32_t next = (g_acm.rx_head + 1u) % ACM_RX_RING_CAP;
        if (next == g_acm.rx_tail)
            break;
        g_acm_rx_ring[g_acm.rx_head] = data[i];
        g_acm.rx_head = next;
    }
}

static void acm_cb_event(const char *msg, [[maybe_unused]] void *ctx)
{
    if (g_acm.con_open)
        printf("%s\n", msg);
}

static const usb_callbacks_t ACM_CBS = {
    .on_serial_rx = acm_cb_rx,
    .on_serial_state = acm_cb_state,
    .on_event = acm_cb_event,
};

void acm_start()
{
    if (!g_acm_inited) {
        memset_explicit(&g_acm, 0, (uint32_t)sizeof(g_acm));
        g_acm.echo = true;
        g_acm.prompt = true;
        g_acm.hist_pos = -1;
        strlcpy(g_acm_serial, "NU8940-", (uint32_t)sizeof(g_acm_serial));
        append_hex(g_acm_serial,
                   (uint32_t)sizeof(g_acm_serial),
                   get_ecid(nullptr, nullptr, nullptr),
                   16u,
                   true);
        g_acm_inited = true;
    }

    acm_reset_line();
    g_acm.rx_head = g_acm.rx_tail = 0u;
    g_acm.pending = ACM_PEND_NONE;
    g_acm.shell_open = g_acm.reopen_shell = g_acm.dtr_banner = false;
    g_acm.con_open = g_acm.screen_owned = false;
    g_acm.raw_rx_active = g_acm.raw_rx_done = false;
    g_acm.line_ready = g_acm.cancel_line = g_acm.clear_redraw = g_acm.eof_exit = false;
    g_acm.ignore_next_lf = false;
    g_acm.running = true;
    usb_init(USB_MODE_ACM, g_acm_serial, "", &ACM_CBS, nullptr);
}

void acm_stop()
{
    if (!g_acm.running)
        return;
    g_acm.running = false;
    g_acm.shell_open = g_acm.reopen_shell = g_acm.dtr_banner = false;
    g_acm.con_open = g_acm.screen_owned = false;
    g_acm.rx_head = g_acm.rx_tail = 0u;
    g_acm.raw_rx_active = g_acm.raw_rx_done = false;
    g_acm.line_ready = g_acm.cancel_line = g_acm.clear_redraw = g_acm.eof_exit = false;
    g_acm.ignore_next_lf = false;
    usb_quiesce();
}

bool acm_take_menu_redraw()
{
    bool v = g_acm.need_menu_redraw;
    g_acm.need_menu_redraw = false;
    return v;
}

bool acm_take_cancel_autoboot()
{
    bool v = g_acm.cancel_autoboot;
    g_acm.cancel_autoboot = false;
    return v;
}

bool acm_screen_owned() { return g_acm.screen_owned; }

void acm_close_screen()
{
    if (g_acm.screen_owned || g_acm.con_open) {
        g_acm.con_open = false;
        g_acm.screen_owned = false;
        g_acm.need_menu_redraw = true;
    }
}

void acm_poll()
{
    if (!g_acm.running)
        return;
    usb_poll();

    do {
        while (g_acm.running && g_acm.rx_tail != g_acm.rx_head && g_acm.pending == ACM_PEND_NONE &&
               !g_acm.dtr_banner && !g_acm.reopen_shell && !g_acm.raw_rx_done && !g_acm.eof_exit &&
               !g_acm.cancel_line && !g_acm.clear_redraw && !g_acm.line_ready) {
            uint8_t c = g_acm_rx_ring[g_acm.rx_tail];
            g_acm.rx_tail = (g_acm.rx_tail + 1u) % ACM_RX_RING_CAP;
            if (g_acm.raw_rx_active) {
                bool was_ignore_lf = g_acm.ignore_next_lf;
                g_acm.ignore_next_lf = false;
                if (was_ignore_lf && c == '\n')
                    continue;
                *(uint8_t *)(uintptr_t)(g_acm.raw_rx_addr + g_acm.raw_rx_got) = c;
                g_acm.raw_rx_got++;
                if (g_acm.raw_rx_got >= g_acm.raw_rx_len) {
                    g_acm.raw_rx_active = false;
                    g_acm.raw_rx_done = true;
                }
                continue;
            }
            acm_process_rx_byte(c);
        }

        if (g_acm.dtr_banner || g_acm.reopen_shell) {
            g_acm.dtr_banner = false;
            g_acm.reopen_shell = false;
            g_acm.shell_open = true;
            acm_reset_line();
            acm_crlf("\r\n\x1b[1;36mnuloader acm shell\x1b[0m (type 'help')");
            acm_prompt();
        }
        if (g_acm.raw_rx_done) {
            g_acm.raw_rx_done = false;
            acm_sha1_t ctx;
            uint8_t dg[20];
            sha1_init(&ctx);
            sha1_update(&ctx, (const void *)(uintptr_t)g_acm.raw_rx_addr, g_acm.raw_rx_len);
            sha1_final(&ctx, dg);
            acm_printf("OK %u sha1:", g_acm.raw_rx_len);
            acm_print_sha1(dg);
            acm_puts("\r\n");
            if (g_acm.shell_open)
                acm_prompt();
        }
        if (g_acm.eof_exit) {
            g_acm.eof_exit = false;
            g_acm.shell_open = false;
            acm_crlf("^D\r\nbye (press Enter to reopen)");
        }
        if (g_acm.cancel_line) {
            g_acm.cancel_line = false;
            if (g_acm.echo)
                acm_puts("^C\r\n");
            if (g_acm.shell_open)
                acm_prompt();
        }
        if (g_acm.clear_redraw) {
            g_acm.clear_redraw = false;
            acm_puts("\x1b[2J\x1b[H");
            if (g_acm.shell_open) {
                acm_prompt();
                if (g_acm.echo && g_acm.line_len > 0u) {
                    usb_serial_write(g_acm.line, g_acm.line_len);
                    if (g_acm.line_len > g_acm.line_pos)
                        acm_tx_move(g_acm.line_len - g_acm.line_pos, 'D');
                }
            }
        }
        if (g_acm.line_ready) {
            g_acm.line_ready = false;
            if (g_acm.echo)
                acm_puts("\r\n");
            if (g_acm.exec_line[0] != '\0') {
                g_acm.cancel_autoboot = true;
                if (g_acm.hist_count == 0u ||
                    strcmp(g_acm.hist[(g_acm.hist_write + ACM_HIST_CAP - 1u) % ACM_HIST_CAP],
                           g_acm.exec_line) != 0) {
                    strlcpy(g_acm.hist[g_acm.hist_write], g_acm.exec_line, ACM_LINE_CAP);
                    g_acm.hist_write = (g_acm.hist_write + 1u) % ACM_HIST_CAP;
                    if (g_acm.hist_count < ACM_HIST_CAP)
                        g_acm.hist_count++;
                }
                acm_exec_line(g_acm.exec_line);
            }
            if (g_acm.running && g_acm.pending == ACM_PEND_NONE && !g_acm.raw_rx_active &&
                g_acm.shell_open)
                acm_prompt();
        }
    } while (g_acm.running && g_acm.rx_tail != g_acm.rx_head && g_acm.pending == ACM_PEND_NONE);

    if (g_acm.pending != ACM_PEND_NONE) {
        acm_pend_t p = g_acm.pending;
        g_acm.pending = ACM_PEND_NONE;
        if (p == ACM_PEND_REBOOT) {
            acm_crlf("rebooting...");
            timer_delay_us(20'000u);
            acm_stop();
            io_reboot();
        }
        if (p == ACM_PEND_DFU || p == ACM_PEND_RECOVERY) {
            acm_printf("entering %s...\r\n", (p == ACM_PEND_DFU) ? "dfu" : "recovery");
            timer_delay_us(20'000u);
            acm_stop();
            io_console_reset();
            (p == ACM_PEND_DFU) ? dfu_boot() : recovery_boot();
            acm_start();
            g_acm.need_menu_redraw = true;
        }
    }
}
