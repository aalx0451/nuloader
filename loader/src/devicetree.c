#include <devicetree.h>
#include <display.h>
#include <fs.h>
#include <hw_regs.h>
#include <mmio.h>
#include <timer.h>

constexpr uint32_t DT_PROP_NAME_LEN = 32u;
constexpr uint32_t DT_PROP_HDR_LEN = 36u;
constexpr uint32_t DT_NODE_HDR_LEN = 8u;

typedef struct {
    uint32_t node_off;
    uint32_t props_off;
    uint32_t nprops;
    uint32_t nchildren;
    uint32_t end_off;
} dt_node_info_t;

typedef struct {
    uint32_t prop_off;
    uint32_t len;
    uint32_t raw_len;
} dt_prop_info_t;

static inline uint32_t dt_read32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void dt_write32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void dt_memzero(void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    for (uint32_t i = 0u; i < len; i++) {
        p[i] = 0u;
    }
}

static void dt_memcpy(void *dst, const void *src, uint32_t len)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0u; i < len; i++) {
        d[i] = s[i];
    }
}

static uint32_t dt_strlen(const char *s)
{
    uint32_t n = 0u;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static bool dt_cstr_eq_n(const char *a, uint32_t max_a, const char *b, uint32_t b_len)
{
    uint32_t alen = 0u;
    while (alen < max_a && a[alen] != '\0') {
        alen++;
    }
    if (alen != b_len) {
        return false;
    }
    for (uint32_t i = 0u; i < b_len; i++) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

static bool dt_parse_node_shallow(dt_tree_t *dt, uint32_t node_off, dt_node_info_t *out)
{
    if (node_off > dt->size || dt->size - node_off < DT_NODE_HDR_LEN) {
        return false;
    }
    uint32_t nprops = dt_read32(dt->buf + node_off);
    uint32_t nchildren = dt_read32(dt->buf + node_off + 4u);
    uint32_t cur = node_off + DT_NODE_HDR_LEN;

    for (uint32_t i = 0u; i < nprops; i++) {
        if (cur == dt->size - DT_PROP_NAME_LEN && dt->size + 8u <= dt->cap) {
            // DeviceTree.bin omits the trailing 8 zero bytes of the final property (len=4, val=0)
            dt_memzero(dt->buf + dt->size, 8u);
            dt_write32(dt->buf + dt->size, 4u);
            dt->size += 8u;
        }
        if (cur > dt->size || dt->size - cur < DT_PROP_HDR_LEN) {
            return false;
        }
        uint32_t len = dt_read32(dt->buf + cur + DT_PROP_NAME_LEN) & 0x7fff'ffffu;
        uint32_t aligned = (len + 3u) & ~3u;
        if (aligned < len || aligned > dt->size - (cur + DT_PROP_HDR_LEN)) {
            return false;
        }
        cur += DT_PROP_HDR_LEN + aligned;
    }

    out->node_off = node_off;
    out->props_off = node_off + DT_NODE_HDR_LEN;
    out->nprops = nprops;
    out->nchildren = nchildren;
    out->end_off = cur;
    return true;
}

static bool dt_find_prop_in_node(dt_tree_t *dt,
                                 const dt_node_info_t *node,
                                 const char *name,
                                 dt_prop_info_t *out)
{
    uint32_t name_len = dt_strlen(name);
    uint32_t cur = node->props_off;
    for (uint32_t i = 0u; i < node->nprops; i++) {
        if (cur > dt->size || dt->size - cur < DT_PROP_HDR_LEN) {
            return false;
        }
        const char *pname = (const char *)(dt->buf + cur);
        uint32_t raw_len = dt_read32(dt->buf + cur + DT_PROP_NAME_LEN);
        uint32_t len = raw_len & 0x7fff'ffffu;
        uint32_t aligned = (len + 3u) & ~3u;
        if (dt_cstr_eq_n(pname, DT_PROP_NAME_LEN, name, name_len)) {
            out->prop_off = cur;
            out->len = len;
            out->raw_len = raw_len;
            return true;
        }
        cur += DT_PROP_HDR_LEN + aligned;
    }
    return false;
}

static bool dt_skip_subtree(dt_tree_t *dt, uint32_t node_off, uint32_t *out_next_off)
{
    dt_node_info_t info;
    if (!dt_parse_node_shallow(dt, node_off, &info)) {
        return false;
    }
    uint32_t cur = info.end_off;
    for (uint32_t c = 0u; c < info.nchildren; c++) {
        if (!dt_skip_subtree(dt, cur, &cur)) {
            return false;
        }
    }
    *out_next_off = cur;
    return true;
}

static bool dt_find_node(dt_tree_t *dt, const char *path, dt_node_info_t *out)
{
    dt_node_info_t cur_node;
    if (!dt_parse_node_shallow(dt, 0u, &cur_node)) {
        return false;
    }

    const char *p = path;
    while (*p == '/') {
        p++;
    }
    if (*p == '\0') {
        *out = cur_node;
        return true;
    }

    while (*p != '\0') {
        const char *seg = p;
        uint32_t seg_len = 0u;
        while (p[seg_len] != '\0' && p[seg_len] != '/') {
            seg_len++;
        }
        p += seg_len;
        while (*p == '/') {
            p++;
        }

        bool found = false;
        uint32_t child_off = cur_node.end_off;
        for (uint32_t c = 0u; c < cur_node.nchildren; c++) {
            dt_node_info_t child;
            if (!dt_parse_node_shallow(dt, child_off, &child)) {
                return false;
            }
            dt_prop_info_t name_prop;
            if (dt_find_prop_in_node(dt, &child, "name", &name_prop)) {
                const char *cname = (const char *)(dt->buf + name_prop.prop_off + DT_PROP_HDR_LEN);
                if (dt_cstr_eq_n(cname, name_prop.len, seg, seg_len)) {
                    cur_node = child;
                    found = true;
                    break;
                }
            }
            if (!dt_skip_subtree(dt, child_off, &child_off)) {
                return false;
            }
        }
        if (!found) {
            return false;
        }
    }

    *out = cur_node;
    return true;
}

static bool dt_prop_is_zero(const dt_tree_t *dt, const dt_prop_info_t *prop)
{
    const uint8_t *val = dt->buf + prop->prop_off + DT_PROP_HDR_LEN;
    for (uint32_t i = 0u; i < prop->len; i++) {
        if (val[i] != 0u) {
            return false;
        }
    }
    return true;
}

static void dt_prop_write_bytes(dt_tree_t *dt,
                                const dt_prop_info_t *prop,
                                const void *data,
                                uint32_t data_len)
{
    uint8_t *dst = dt->buf + prop->prop_off + DT_PROP_HDR_LEN;
    uint32_t copy_len = (data_len < prop->len) ? data_len : prop->len;
    dt_memzero(dst, prop->len);
    dt_memcpy(dst, data, copy_len);
}

static void dt_set_bytes(dt_tree_t *dt,
                         const dt_node_info_t *node,
                         const char *name,
                         const void *data,
                         uint32_t len,
                         bool only_if_zero)
{
    dt_prop_info_t prop;
    if (!dt_find_prop_in_node(dt, node, name, &prop)) {
        return;
    }
    if (only_if_zero && !dt_prop_is_zero(dt, &prop)) {
        return;
    }
    dt_prop_write_bytes(dt, &prop, data, len);
}

static void dt_set_u32(dt_tree_t *dt,
                       const dt_node_info_t *node,
                       const char *name,
                       uint32_t val,
                       bool only_if_zero)
{
    uint8_t b[4];
    dt_write32(b, val);
    dt_set_bytes(dt, node, name, b, 4u, only_if_zero);
}

static void dt_set_u32_pair(dt_tree_t *dt,
                            const dt_node_info_t *node,
                            const char *name,
                            uint32_t a,
                            uint32_t b,
                            bool only_if_zero)
{
    uint8_t raw[8];
    dt_write32(raw + 0u, a);
    dt_write32(raw + 4u, b);
    dt_set_bytes(dt, node, name, raw, 8u, only_if_zero);
}

static void dt_set_u32_array(dt_tree_t *dt,
                             const dt_node_info_t *node,
                             const char *name,
                             const uint32_t *vals,
                             uint32_t count,
                             bool only_if_zero)
{
    dt_prop_info_t prop;
    if (!dt_find_prop_in_node(dt, node, name, &prop)) {
        return;
    }
    if (only_if_zero && !dt_prop_is_zero(dt, &prop)) {
        return;
    }
    uint8_t *dst = dt->buf + prop.prop_off + DT_PROP_HDR_LEN;
    dt_memzero(dst, prop.len);
    uint32_t max_words = prop.len / 4u;
    uint32_t n = (count < max_words) ? count : max_words;
    for (uint32_t i = 0u; i < n; i++) {
        dt_write32(dst + i * 4u, vals[i]);
    }
}

static void dt_set_str(dt_tree_t *dt,
                       const dt_node_info_t *node,
                       const char *name,
                       const char *str,
                       bool only_if_zero)
{
    dt_set_bytes(dt, node, name, str, dt_strlen(str) + 1u, only_if_zero);
}

static void dt_rename_prop(dt_tree_t *dt, const dt_prop_info_t *prop, const char *new_name)
{
    uint8_t *dst = dt->buf + prop->prop_off;
    uint32_t nlen = dt_strlen(new_name);
    if (nlen >= DT_PROP_NAME_LEN) {
        nlen = DT_PROP_NAME_LEN - 1u;
    }
    dt_memzero(dst, DT_PROP_NAME_LEN);
    dt_memcpy(dst, new_name, nlen);
}

static void dt_hide_prop(dt_tree_t *dt, const dt_node_info_t *node, const char *name)
{
    dt_prop_info_t prop;
    if (dt_find_prop_in_node(dt, node, name, &prop)) {
        dt->buf[prop.prop_off] = '~';
    }
}

static bool dt_set_from_syscfg(dt_tree_t *dt,
                               const dt_node_info_t *node,
                               const char *prop_name,
                               uint32_t tag,
                               bool hide_if_missing)
{
    dt_prop_info_t prop;
    if (!dt_find_prop_in_node(dt, node, prop_name, &prop)) {
        return false;
    }

    const void *data = nullptr;
    uint32_t sz = 0u;
    if (!fs_syscfg_find(tag, &data, &sz) || data == nullptr || sz == 0u) {
        if (hide_if_missing && dt_prop_is_zero(dt, &prop)) {
            dt->buf[prop.prop_off] = '~';
        }
        return false;
    }

    if (dt_prop_is_zero(dt, &prop)) {
        dt_prop_write_bytes(dt, &prop, data, sz);
    }
    return true;
}

bool dt_init(dt_tree_t *dt, void *buf, uint32_t raw_size, uint32_t cap)
{
    dt->buf = (uint8_t *)buf;
    dt->size = raw_size;
    dt->cap = cap;

    uint32_t end_off = 0u;
    return dt_skip_subtree(dt, 0u, &end_off);
}

bool dt_add_memory_map(dt_tree_t *dt, const char *name, uint32_t addr, uint32_t size)
{
    dt_node_info_t mmap;
    if (!dt_find_node(dt, "chosen/memory-map", &mmap)) {
        return false;
    }

    dt_prop_info_t existing;
    if (dt_find_prop_in_node(dt, &mmap, name, &existing)) {
        uint8_t raw[8];
        dt_write32(raw + 0u, addr);
        dt_write32(raw + 4u, size);
        dt_prop_write_bytes(dt, &existing, raw, 8u);
        return true;
    }

    for (uint32_t idx = 0u; idx < 16u; idx++) {
        char slot_name[32];
        static constexpr char PFX[] = "MemoryMapReserved-";
        uint32_t p = 0u;
        for (uint32_t k = 0u; PFX[k] != '\0'; k++) {
            slot_name[p++] = PFX[k];
        }
        if (idx >= 10u) {
            slot_name[p++] = (char)('0' + (idx / 10u));
        }
        slot_name[p++] = (char)('0' + (idx % 10u));
        slot_name[p] = '\0';

        dt_prop_info_t slot;
        if (dt_find_prop_in_node(dt, &mmap, slot_name, &slot)) {
            dt_rename_prop(dt, &slot, name);
            uint8_t raw[8];
            dt_write32(raw + 0u, addr);
            dt_write32(raw + 4u, size);
            dt_prop_write_bytes(dt, &slot, raw, 8u);
            return true;
        }
    }

    return false;
}

static void dt_patch_chosen(dt_tree_t *dt, uint32_t v_rotate_deg, uint32_t v_scale)
{
    dt_node_info_t chosen;
    if (!dt_find_node(dt, "chosen", &chosen)) {
        return;
    }

    dt_set_str(dt, &chosen, "firmware-version", "nuloader", true);
    dt_set_str(dt, &chosen, "dram-vendor", "Samsung", true);
    dt_set_str(
        dt,
        &chosen,
        "root-matching",
        "<dict><key>IOProviderClass</key><string>IOMedia</string>"
        "<key>IOPropertyMatch</key><dict><key>Partition ID</key><integer>1</integer></dict></dict>",
        true);

    dt_set_u32(dt, &chosen, "chip-id", 0x8940u, true);
    dt_set_u32(dt, &chosen, "board-id", 6u, true);
    dt_set_u32(dt, &chosen, "display-rotation", v_rotate_deg, true);
    dt_set_u32(dt, &chosen, "display-scale", v_scale, true);
    dt_set_u32(dt, &chosen, "system-trusted", 1u, true);
    dt_set_u32(dt, &chosen, "production-cert", 1u, true);
    dt_set_u32(dt, &chosen, "secure-boot", 1u, true);
    dt_set_u32(dt, &chosen, "gid-aes-key", 1u, true);
    dt_set_u32(dt, &chosen, "uid-aes-key", 1u, true);

    uint32_t lo = mmio_read32(CHIPID_BASE + CHIPID_ECIDLO);
    uint32_t hi = mmio_read32(CHIPID_BASE + CHIPID_ECIDHI);
    if (lo != 0u || hi != 0u) {
        uint64_t ecid = 0ull;
        ecid |= (uint64_t)(lo & ((1u << 21) - 1u));
        ecid <<= 5u;
        ecid |= (uint64_t)((lo >> 21u) & 0x1fu);
        ecid <<= 8u;
        ecid |= (uint64_t)((hi >> 2u) & 0xffu);
        ecid <<= 6u;
        ecid |= (uint64_t)((lo >> 26u) & 0x3fu);
        ecid <<= 2u;
        ecid |= (uint64_t)(hi & 0x3u);

        uint32_t ecid_words[2] = {(uint32_t)ecid, (uint32_t)(ecid >> 32u)};
        uint32_t die_words[2] = {lo, hi};
        dt_set_u32_array(dt, &chosen, "unique-chip-id", ecid_words, 2u, true);
        dt_set_u32_array(dt, &chosen, "die-id", die_words, 2u, true);
    }

    if (!dt_set_from_syscfg(dt, &chosen, "software-behavior", 'SwBh', false)) {
        static constexpr uint32_t SW_BEHAVIOR[4] = {0x11u, 0u, 0u, 0u};
        dt_set_u32_array(dt, &chosen, "software-behavior", SW_BEHAVIOR, 4u, true);
    }
    (void)dt_set_from_syscfg(dt, &chosen, "software-bundle-version", 'SBVr', false);
    (void)dt_set_from_syscfg(dt, &chosen, "mac-address-wifi0", 'WMac', true);
    (void)dt_set_from_syscfg(dt, &chosen, "mac-address-bluetooth0", 'BMac', true);
    (void)dt_set_from_syscfg(dt, &chosen, "mac-address-ethernet0", 'EMac', true);

    uint64_t s = timer_ticks() | 1ull;
    uint8_t seed[64];
    for (uint32_t i = 0u; i < (uint32_t)sizeof(seed); i++) {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        seed[i] = (uint8_t)((s & 0xffu) | 1u);
    }
    dt_set_bytes(dt, &chosen, "random-seed", seed, (uint32_t)sizeof(seed), true);

    dt_prop_info_t nvram;
    if (dt_find_prop_in_node(dt, &chosen, "nvram-proxy-data", &nvram) &&
        dt_prop_is_zero(dt, &nvram) && nvram.len >= 16u) {
        uint8_t hdr[16];
        dt_memzero(hdr, 16u);
        uint16_t blocks = (uint16_t)(nvram.len / 16u);
        hdr[0] = 0x7fu;
        hdr[2] = (uint8_t)(blocks & 0xffu);
        hdr[3] = (uint8_t)(blocks >> 8);
        dt_memcpy(hdr + 4u, "free", 4u);
        uint32_t sum = hdr[0];
        for (uint32_t i = 2u; i < 16u; i++) {
            sum += hdr[i];
        }
        while (sum > 0xffu) {
            sum = (sum & 0xffu) + (sum >> 8);
        }
        hdr[1] = (uint8_t)sum;
        dt_memcpy(dt->buf + nvram.prop_off + DT_PROP_HDR_LEN, hdr, 16u);
    }

    dt_node_info_t iboot;
    if (dt_find_node(dt, "chosen/iBoot", &iboot)) {
        dt_set_u32(dt, &iboot, "start-time", 0x0010'0000u, true);
        dt_set_u32(dt, &iboot, "debug-wait-start", 0x0020'0000u, true);
        dt_set_u32(dt, &iboot, "load-kernel-start", 0x0030'0000u, true);
        dt_set_u32(dt, &iboot, "populate-registry-time", 0x0040'0000u, true);
    }
}

static inline uint32_t d1946_buck_value(uint32_t mv)
{
    if (mv < 600u) {
        return 0u;
    }
    return (((mv - 600u) * 1000u) + 3124u) / 3125u;
}

static void dt_get_chip_voltages(uint32_t cpu_voltages[3], uint32_t soc_voltages[3])
{
    uint32_t f0 = mmio_read32(CHIPID_BASE + 0x00u);
    uint32_t f1 = mmio_read32(CHIPID_BASE + 0x04u);

    uint32_t cpu_bin = (uint32_t)(((((uint64_t)f1 << 32u) | (uint64_t)f0) >> 28u) & 0x1ffu);
    if (cpu_bin == 0u) {
        cpu_voltages[0] = 1000u;
        cpu_voltages[1] = 1150u;
        cpu_voltages[2] = 1250u;
    } else {
        cpu_voltages[0] = 875u + 25u * ((cpu_bin >> 6u) & 7u);
        cpu_voltages[1] = 975u + 25u * ((cpu_bin >> 3u) & 7u);
        cpu_voltages[2] = 1075u + 25u * ((cpu_bin >> 0u) & 7u);
    }

    uint32_t soc_bin = (f1 >> 5u) & 0x1ffu;
    if (soc_bin == 0u) {
        soc_voltages[0] = 1000u;
        soc_voltages[1] = 1100u;
        soc_voltages[2] = 1200u;
    } else {
        soc_voltages[0] = 875u + 25u * ((soc_bin >> 6u) & 7u);
        soc_voltages[1] = 975u + 25u * ((soc_bin >> 3u) & 7u);
        soc_voltages[2] = 1075u + 25u * ((soc_bin >> 0u) & 7u);
    }
}

static void dt_patch_pmgr_and_cpu(dt_tree_t *dt)
{
    dt_node_info_t cpu0;
    if (dt_find_node(dt, "cpus/cpu0", &cpu0)) {
        dt_set_u32(dt, &cpu0, "bus-frequency", 0x0ee6'b280u, true);
        dt_set_u32(dt, &cpu0, "clock-frequency", 0x3b9a'ca00u, true);
        dt_set_u32(dt, &cpu0, "timebase-frequency", 0x016e'3600u, true);
        dt_set_u32(dt, &cpu0, "fixed-frequency", 0x016e'3600u, true);
        dt_set_u32(dt, &cpu0, "peripheral-frequency", 0x061d'8d40u, true);
        dt_set_u32(dt, &cpu0, "memory-frequency", 0x17d7'8400u, true);
        dt_set_str(dt, &cpu0, "state", "running", true);
    }

    dt_node_info_t cpu1;
    if (dt_find_node(dt, "cpus/cpu1", &cpu1)) {
        dt_set_u32(dt, &cpu1, "reg", 1u, true);
        dt_set_u32(dt, &cpu1, "bus-frequency", 0x0ee6'b280u, true);
        dt_set_u32(dt, &cpu1, "clock-frequency", 0x3b9a'ca00u, true);
        dt_set_u32(dt, &cpu1, "timebase-frequency", 0x016e'3600u, true);
        dt_set_str(dt, &cpu1, "state", "waiting", true);
    }

    dt_node_info_t arm_io;
    if (dt_find_node(dt, "arm-io", &arm_io)) {
        uint32_t ecid_hi = mmio_read32(CHIPID_BASE + CHIPID_ECIDHI);
        uint32_t chip_rev = (((ecid_hi >> 13) & 0x7u) << 4) | ((ecid_hi >> 10) & 0x7u);
        if (chip_rev < 0x21u) {
            chip_rev = 0x21u;
        }
        dt_set_u32(dt, &arm_io, "chip-revision", chip_rev, true);
        dt_set_u32(dt, &arm_io, "usbphy-frequency", 0x016e'3600u, true);

        static constexpr uint32_t CLOCK_FREQS[64] = {
            0x016e'3600u, 0x3b9a'ca00u, 0x0000'0000u, 0x17d7'8400u, 0x3d27'8480u, 0x0000'0000u,
            0x0000'0000u, 0x02dc'6c00u, 0x3b9a'ca00u, 0x1dcd'6500u, 0x0ee6'b280u, 0x1dcd'6500u,
            0x17d7'8400u, 0x17d7'8400u, 0x0c3b'1a80u, 0x1e93'c240u, 0x1462'8180u, 0x0000'0000u,
            0x0000'0000u, 0x0000'0000u, 0x0413'b380u, 0x0c3b'1a80u, 0x0000'0000u, 0x0f49'e120u,
            0x0c3b'1a80u, 0x0f49'e120u, 0x030e'c6a0u, 0x0000'0000u, 0x0413'b380u, 0x0337'f980u,
            0x0187'6350u, 0x030e'c6a0u, 0x1462'8180u, 0x0a31'40c0u, 0x07a4'f090u, 0x0a31'40c0u,
            0x01da'68ddu, 0x0187'6350u, 0x0c3b'1a80u, 0x0f49'e120u, 0x0f49'e120u, 0x0c3b'1a80u,
            0x0c3b'1a80u, 0x0c3b'1a80u, 0x0c3b'1a80u, 0x061d'8d40u, 0x061d'8d40u, 0x0a31'40c0u,
            0x061d'8d40u, 0x061d'8d40u, 0x016e'3600u, 0x016e'3600u, 0x030e'c6a0u, 0x016e'3600u,
            0x016e'3600u, 0x000f'4240u, 0x0000'c350u, 0x0000'0000u, 0x02dc'6c00u, 0x00b7'1b00u,
            0x1462'8180u, 0x0000'0000u, 0x17d7'8400u, 0x0beb'c200u,
        };
        dt_set_u32_array(dt, &arm_io, "clock-frequencies", CLOCK_FREQS, 64u, true);
    }

    uint32_t cpu_v[3] = {};
    uint32_t soc_v[3] = {};
    dt_get_chip_voltages(cpu_v, soc_v);

    bool has_vstates_pairs = false;
    dt_node_info_t pmgr;
    if (dt_find_node(dt, "arm-io/pmgr", &pmgr)) {
        static constexpr uint32_t CPU_CLK_CFGS_2[3] = {0x9001'1042u, 0x9001'1041u, 0u};
        static constexpr uint32_t CPU_CLK_CFGS_3[3] = {0x9001'1042u, 0x9001'1041u, 0x9001'1041u};
        static constexpr uint32_t VOLTAGE_STATES0_2[2] = {2u, 1u};
        static constexpr uint32_t VOLTAGE_STATES1_3[3] = {0x0002'0000u, 0x0001'0000u, 0u};
        static constexpr uint32_t FW_V_STATES[2] = {3u, 2u};
        static constexpr uint32_t FW_M_STATES[4] = {2u, 3u, 4u, 5u};
        static constexpr uint32_t BRIDGE_SETTINGS[128] = {
            0x0000'001cu, 0x0000'0707u, 0x0000'0020u, 0x0000'0404u, 0x0000'0030u, 0x0000'0707u,
            0x0000'0034u, 0x0000'0404u, 0x0000'0004u, 0x0000'0808u, 0x0000'0008u, 0x0000'0808u,
            0x0001'0408u, 0x0000'0000u, 0x0001'0408u, 0x0100'0001u, 0x0001'0408u, 0x0200'0102u,
            0x0001'0408u, 0x0300'0103u, 0x0001'040cu, 0x0000'0000u, 0x0001'040cu, 0x0100'0001u,
            0x0001'040cu, 0x0200'0102u, 0x0001'040cu, 0x0300'0103u, 0x0000'000cu, 0x0101'0101u,
            0x0000'0010u, 0x0101'0101u, 0x0000'0000u, 0x0000'0000u, 0x0002'0010u, 0x0000'1010u,
            0x0002'0014u, 0x0000'0808u, 0x0002'0028u, 0x0000'1010u, 0x0002'002cu, 0x0000'0808u,
            0x0002'0000u, 0x0000'3f3fu, 0x0002'0004u, 0x0000'0f0fu, 0x0003'0408u, 0x0000'0000u,
            0x0003'0408u, 0x0100'0001u, 0x0003'0408u, 0x0200'0002u, 0x0003'0408u, 0x0300'0003u,
            0x0003'040cu, 0x0000'0000u, 0x0003'040cu, 0x0100'0001u, 0x0003'040cu, 0x0200'0002u,
            0x0003'040cu, 0x0300'0003u, 0x0002'0048u, 0x0000'0000u, 0x0002'0018u, 0x0000'0003u,
            0x0002'0030u, 0x0000'0003u, 0x0000'0000u, 0x0000'0000u, 0x0004'0024u, 0x0000'3f3fu,
            0x0004'0020u, 0x0000'0f0fu, 0x0004'0004u, 0x0000'0c0cu, 0x0004'000cu, 0x0000'1010u,
            0x0004'001cu, 0x0000'0c0cu, 0x0004'0018u, 0x0000'1010u, 0x0005'0408u, 0x0000'0000u,
            0x0005'0408u, 0x0100'0001u, 0x0005'0408u, 0x0200'0002u,
        };

        dt_prop_info_t vs1_prop;
        if (dt_find_prop_in_node(dt, &pmgr, "voltage-states1", &vs1_prop) && vs1_prop.len >= 24u) {
            has_vstates_pairs = true;
            uint32_t v_states1[6] = {
                0x0002'0000u,
                cpu_v[0],
                0x0001'0000u,
                cpu_v[1],
                0x0001'0000u,
                cpu_v[2],
            };
            dt_set_u32_array(dt, &pmgr, "cpu-clk-cfgs", CPU_CLK_CFGS_3, 3u, false);
            dt_set_u32_array(dt, &pmgr, "voltage-states1", v_states1, 6u, false);
        } else {
            dt_set_u32_array(dt, &pmgr, "cpu-clk-cfgs", CPU_CLK_CFGS_2, 3u, false);
            dt_set_u32_array(dt, &pmgr, "voltage-states1", VOLTAGE_STATES1_3, 3u, false);
        }

        dt_prop_info_t vs0_prop;
        if (dt_find_prop_in_node(dt, &pmgr, "voltage-states0", &vs0_prop)) {
            if (vs0_prop.len >= 24u) {
                uint32_t v_states0[6] = {3u, soc_v[0], 2u, soc_v[1], 1u, soc_v[2]};
                dt_set_u32_array(dt, &pmgr, "voltage-states0", v_states0, 6u, false);
            } else if (vs0_prop.len >= 16u) {
                uint32_t v_states0[4] = {2u, soc_v[0], 1u, soc_v[2]};
                dt_set_u32_array(dt, &pmgr, "voltage-states0", v_states0, 4u, false);
            } else {
                dt_set_u32_array(dt, &pmgr, "voltage-states0", VOLTAGE_STATES0_2, 2u, false);
            }
        }

        dt_set_u32_array(dt, &pmgr, "firmware-v-perf-states", FW_V_STATES, 2u, true);
        dt_set_u32(dt, &pmgr, "firmware-p-perf-state", 5u, true);
        dt_set_u32_array(dt, &pmgr, "firmware-m-perf-states", FW_M_STATES, 4u, true);
        dt_set_u32(dt, &pmgr, "nominal-performance0", 1u, true);
        dt_set_u32(dt, &pmgr, "nominal-performance1", 0x10000u, true);
        dt_set_u32_array(dt, &pmgr, "bridge-settings", BRIDGE_SETTINGS, 128u, true);
    }

    dt_node_info_t dwi;
    if (dt_find_node(dt, "arm-io/dwi", &dwi)) {
        dt_prop_info_t b2_prop;
        if (dt_find_prop_in_node(dt, &dwi, "voltages-buck2", &b2_prop) && b2_prop.len >= 12u) {
            uint32_t buck2_vals[3] = {
                d1946_buck_value(soc_v[0]),
                d1946_buck_value(soc_v[1]),
                d1946_buck_value(soc_v[2]),
            };
            dt_set_u32_array(dt, &dwi, "voltages-buck2", buck2_vals, 3u, false);
        } else {
            uint32_t buck2_vals[2] = {
                d1946_buck_value(soc_v[0]),
                d1946_buck_value(soc_v[2]),
            };
            dt_set_u32_array(dt, &dwi, "voltages-buck2", buck2_vals, 2u, false);
        }

        uint32_t buck0_vals[3] = {
            d1946_buck_value(cpu_v[0]),
            d1946_buck_value(has_vstates_pairs ? cpu_v[1] : cpu_v[2]),
            d1946_buck_value(has_vstates_pairs ? cpu_v[2] : cpu_v[0]),
        };
        dt_set_u32_array(dt, &dwi, "voltages-buck0", buck0_vals, 3u, false);
    }

    dt_node_info_t otg;
    if (dt_find_node(dt, "arm-io/otgphyctrl", &otg)) {
        dt_set_u32(dt, &otg, "phy-tuning-val", 0x0000'0f13u, true);
    }

    dt_node_info_t charger;
    if (dt_find_node(dt, "charger", &charger)) {
        dt_set_u32(dt, &charger, "boot-voltage", 0x0000'0faau, true);
    }
}

static void dt_patch_syscfg_peripherals(dt_tree_t *dt)
{
    dt_node_info_t product;
    if (dt_find_node(dt, "product", &product)) {
        (void)dt_set_from_syscfg(dt, &product, "device-color-legacy", 'ClrC', false);
        (void)dt_set_from_syscfg(dt, &product, "device-colors", 'DClr', false);
        if (dt_set_from_syscfg(dt, &product, "primary-calibration-matrix", 'DPCl', false)) {
            dt_prop_info_t prop;
            if (dt_find_prop_in_node(dt, &product, "primary-calibration-matrix", &prop) &&
                prop.len >= 4u) {
                uint8_t *p = dt->buf + prop.prop_off + DT_PROP_HDR_LEN;
                if (dt_read32(p) == 0x0100'0000u) {
                    for (uint32_t off = 0u; off + 4u <= prop.len; off += 4u) {
                        uint32_t v = dt_read32(p + off);
                        uint32_t sw = ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) |
                                      ((v >> 8) & 0xff00u) | ((v >> 24) & 0xffu);
                        dt_write32(p + off, sw);
                    }
                }
            }
        }
    }

    dt_node_info_t sdio;
    if (dt_find_node(dt, "arm-io/sdio", &sdio)) {
        (void)dt_set_from_syscfg(dt, &sdio, "local-mac-address", 'WMac', false);
        (void)dt_set_from_syscfg(dt, &sdio, "tx-calibration-2.4", 'W24G', false);
        (void)dt_set_from_syscfg(dt, &sdio, "tx-calibration-5.0", 'W50G', false);
        (void)dt_set_from_syscfg(dt, &sdio, "rx-calibration-2.4", 'W24R', false);
        (void)dt_set_from_syscfg(dt, &sdio, "rx-calibration-5.0", 'W50R', false);
        (void)dt_set_from_syscfg(dt, &sdio, "rx-calibration-temp", 'WRxT', false);
        (void)dt_set_from_syscfg(dt, &sdio, "freq-group-2g-calibration", 'FG2G', false);
        (void)dt_set_from_syscfg(dt, &sdio, "wireless-board-snum", 'WBSn', false);
        (void)dt_set_from_syscfg(dt, &sdio, "wifi-calibration-msf", 'WCAL', false);
    }

    dt_node_info_t usbdev;
    if (dt_find_node(dt, "arm-io/usb-complex/usb-device", &usbdev)) {
        (void)dt_set_from_syscfg(dt, &usbdev, "host-mac-address", 'WMac', false);
        (void)dt_set_from_syscfg(dt, &usbdev, "device-mac-address", 'EMac', false);
    }

    dt_node_info_t bt;
    if (dt_find_node(dt, "arm-io/uart3/bluetooth", &bt)) {
        (void)dt_set_from_syscfg(dt, &bt, "local-mac-address", 'BMac', false);
        (void)dt_set_from_syscfg(dt, &bt, "bluetooth-tx-calibration", 'BTTx', true);
        (void)dt_set_from_syscfg(dt, &bt, "bluetooth-rx-calibration", 'BTRx', true);
    }

    dt_node_info_t mt;
    if (dt_find_node(dt, "arm-io/spi1/multi-touch", &mt)) {
        (void)dt_set_from_syscfg(dt, &mt, "multi-touch-calibration", 'MtCl', false);
    }

    dt_node_info_t prox;
    if (dt_find_node(dt, "arm-io/i2c1/prox", &prox)) {
        (void)dt_set_from_syscfg(dt, &prox, "prox-bottom-calibration", 'PBCl', false);
        (void)dt_set_from_syscfg(dt, &prox, "prox-temp-base", 'PBTb', false);
        (void)dt_set_from_syscfg(dt, &prox, "prox-centerpoint-base", 'PBCb', false);
        (void)dt_set_from_syscfg(dt, &prox, "prox-calibration-blob", 'CPCl', false);
    }

    dt_node_info_t als;
    if (dt_find_node(dt, "arm-io/i2c2/als", &als)) {
        (void)dt_set_from_syscfg(dt, &als, "backlight-leakage-channel0", 'ALC0', false);
        (void)dt_set_from_syscfg(dt, &als, "backlight-leakage-channel1", 'ALC1', false);
        (void)dt_set_from_syscfg(dt, &als, "alsCalibration", 'AlsC', false);
        (void)dt_set_from_syscfg(dt, &als, "als-colorCfg", 'ClrC', false);
    }

    dt_node_info_t gyro;
    if (dt_find_node(dt, "arm-io/i2c2/gyro", &gyro)) {
        (void)dt_set_from_syscfg(dt, &gyro, "low-temp-offset", 'LTGO', false);
        (void)dt_set_from_syscfg(dt, &gyro, "high-temp-offset", 'HTGO', false);
        (void)dt_set_from_syscfg(dt, &gyro, "gyro-sensitivity-calibration", 'GSCl', false);
        (void)dt_set_from_syscfg(dt, &gyro, "gyro-temp-table", 'GYTT', false);
        (void)dt_set_from_syscfg(dt, &gyro, "gyro-interrupt-calibration", 'GICl', false);
    }

    dt_node_info_t accel;
    if (dt_find_node(dt, "arm-io/i2c2/accelerometer", &accel)) {
        (void)dt_set_from_syscfg(dt, &accel, "low-temp-accel-offset", 'LTAO', false);
        (void)dt_set_from_syscfg(dt, &accel, "accel-sensitivity-calibration", 'ASCl', false);
    }

    dt_node_info_t isp;
    if (dt_find_node(dt, "arm-io/isp", &isp)) {
        (void)dt_set_from_syscfg(dt, &isp, "camera-calibration", 'CmCl', false);
        uint8_t nobc[4] = {};
        if (fs_syscfg_copy('NoBC', nobc, 4u) == 4u && (dt_read32(nobc) & 1u) != 0u) {
            dt_hide_prop(dt, &isp, "camera-rear");
        }
    }

    dt_node_info_t bb;
    if (dt_find_node(dt, "baseband", &bb)) {
        (void)dt_set_from_syscfg(dt, &bb, "battery-id", 'Batt', false);
        (void)dt_set_from_syscfg(dt, &bb, "region-sku", 'RSKU', false);
    }

    dt_node_info_t chg;
    if (dt_find_node(dt, "charger", &chg)) {
        (void)dt_set_from_syscfg(dt, &chg, "battery-id", 'Batt', false);
        dt_set_u32(dt, &chg, "usb-input-limit-max", 2100u, true);
    }
}

static void dt_patch_display(dt_tree_t *dt)
{
    display_panel_info_t pinfo;
    bool has_panel = display_get_panel_info(&pinfo);
    uint32_t panel_id = has_panel ? pinfo.panel_id : 0xa1e3'0cc9u;

    dt_node_info_t clcd;
    if (dt_find_node(dt, "arm-io/clcd", &clcd)) {
        dt_set_u32(dt, &clcd, "dot-pitch", has_panel ? pinfo.dot_pitch : 0x84u, !has_panel);
        if (has_panel) {
            dt_set_u32(dt, &clcd, "display-default-color", pinfo.default_color, false);
        }
    }

    dt_node_info_t lcd;
    if (dt_find_node(dt, "arm-io/mipi-dsim/lcd", &lcd)) {
        dt_set_u32(dt, &lcd, "lcd-panel-id", panel_id, !has_panel);
        if (has_panel) {
            dt_set_bytes(dt, &lcd, "raw-panel-id", pinfo.raw_panel_id, 15u, false);
        } else {
            static constexpr uint32_t RAW_PANEL_ID[4] = {0x09c9'e3a1u, 0u, 0u, 0x1064u};
            dt_set_u32_array(dt, &lcd, "raw-panel-id", RAW_PANEL_ID, 4u, true);
        }
    }

    dt_node_info_t bl;
    if (dt_find_node(dt, "backlight", &bl)) {
        if (has_panel) {
            dt_set_u32(dt, &bl, "display-backlight-calibration", pinfo.backlight_cal, false);
        }
        dt_prop_info_t bl_id;
        if (dt_find_prop_in_node(dt, &bl, "backlight-id", &bl_id) && bl_id.len >= 4u) {
            uint32_t cur = dt_read32(dt->buf + bl_id.prop_off + DT_PROP_HDR_LEN);
            if (cur == 0xffff'ffffu) {
                uint8_t raw[4];
                dt_write32(raw, (panel_id >> 8) & 0xffu);
                dt_prop_write_bytes(dt, &bl_id, raw, 4u);
            }
        }
    }
}

static void dt_patch_nand(dt_tree_t *dt)
{
    dt_node_info_t disk;
    if (!dt_find_node(dt, "arm-io/flash-controller0/disk", &disk)) {
        return;
    }

    uint32_t readid = fs_nand_readid();
    if (readid == 0u) {
        readid = 0x8294'4d45u;
    }

    dt_set_u32(dt, &disk, "device-readid", readid, true);
    dt_set_u32(dt, &disk, "#ce", 8u, true);
    dt_set_u32(dt, &disk, "#ce-blocks", 4096u, true);
    dt_set_u32(dt, &disk, "#block-pages", 256u, true);
    dt_set_u32(dt, &disk, "#page-bytes", 8192u, true);
    dt_set_u32(dt, &disk, "#spare-bytes", 640u, true);
    dt_set_u32(dt, &disk, "logical-page-size", 8192u, true);
    dt_set_u32(dt, &disk, "ecc-correctable", 30u, true);
    dt_set_u32(dt, &disk, "ecc-threshold", 24u, true);
    dt_set_u32(dt, &disk, "meta-per-logical-page", 12u, true);
    dt_set_u32(dt, &disk, "valid-meta-per-logical-page", 10u, true);
    dt_set_u32(dt, &disk, "bbt-format", 9u, true);
    dt_set_u32(dt, &disk, "ce-bitmap", 0x0f0fu, true);
    dt_set_u32(dt, &disk, "vendor-type", 0x0015'0011u, true);
    dt_set_u32(dt, &disk, "#databus", 2u, true);
    dt_set_u32(dt, &disk, "#die-ce", 1u, true);
    dt_set_u32(dt, &disk, "read-setup-clks", 3u, true);
    dt_set_u32(dt, &disk, "read-hold-clks", 1u, true);
    dt_set_u32(dt, &disk, "read-dccycle-clks", 2u, true);
    dt_set_u32(dt, &disk, "write-setup-clks", 2u, true);
    dt_set_u32(dt, &disk, "write-hold-clks", 1u, true);
}

bool dt_patch_s5l8940x(dt_tree_t *dt,
                       const macho_image_t *img,
                       uint32_t vram_addr,
                       uint32_t vram_size,
                       uint32_t pram_addr,
                       uint32_t pram_size,
                       uint32_t v_rotate_deg,
                       uint32_t v_scale)
{
    dt_node_info_t root;
    if (dt_find_node(dt, "/", &root)) {
        dt_set_str(dt, &root, "platform-name", "s5l8940x", true);
        dt_set_u32(dt, &root, "clock-frequency", 0x0ee6'b280u, true);

        if (!dt_set_from_syscfg(dt, &root, "serial-number", 'SrNm', false)) {
            dt_set_str(dt, &root, "serial-number", "000000000000", true);
        }
        if (!dt_set_from_syscfg(dt, &root, "mlb-serial-number", 'MLB#', false)) {
            dt_set_str(dt, &root, "mlb-serial-number", "00000000000000000", true);
        }
        if (!dt_set_from_syscfg(dt, &root, "model-number", 'Mod#', false)) {
            dt_set_str(dt, &root, "model-number", "MC775", true);
        }
        (void)dt_set_from_syscfg(dt, &root, "regulatory-model-number", 'RMd#', true);
        if (!dt_set_from_syscfg(dt, &root, "config-number", 'CFG#', false)) {
            dt_set_str(dt, &root, "config-number", "K94-RISA/*/*/0001/RAMP", true);
        }
        if (!dt_set_from_syscfg(dt, &root, "region-info", 'Regn', false)) {
            dt_set_str(dt, &root, "region-info", "E/A", true);
        }
        (void)dt_set_from_syscfg(dt, &root, "local-mac-address", 'EMac', false);
    }

    dt_node_info_t node;
    if (dt_find_node(dt, "vram", &node)) {
        dt_set_u32_pair(dt, &node, "reg", vram_addr, vram_size, false);
    }
    if (dt_find_node(dt, "pram", &node)) {
        dt_set_u32_pair(dt, &node, "reg", pram_addr, pram_size, false);
    }

    for (uint32_t i = 0u; i < img->seg_count; i++) {
        char mm_name[32];
        static constexpr char PFX[] = "Kernel-";
        uint32_t p = 0u;
        for (uint32_t k = 0u; PFX[k] != '\0'; k++) {
            mm_name[p++] = PFX[k];
        }
        for (uint32_t k = 0u; k < 16u && img->segs[i].name[k] != '\0' && p + 1u < sizeof(mm_name);
             k++) {
            mm_name[p++] = img->segs[i].name[k];
        }
        mm_name[p] = '\0';
        if (!dt_add_memory_map(dt, mm_name, img->segs[i].paddr, img->segs[i].size)) {
            return false;
        }
    }

    dt_patch_chosen(dt, v_rotate_deg, v_scale);
    dt_patch_pmgr_and_cpu(dt);
    dt_patch_syscfg_peripherals(dt);
    dt_patch_nand(dt);
    dt_patch_display(dt);
    return true;
}

void dt_set_debug_enabled(dt_tree_t *dt, bool enabled)
{
    dt_node_info_t chosen;
    if (!dt_find_node(dt, "chosen", &chosen)) {
        return;
    }

    dt_prop_info_t prop;
    if (dt_find_prop_in_node(dt, &chosen, "debug-enabled", &prop)) {
        uint8_t raw[4];
        dt_write32(raw, enabled ? 1u : 0u);
        dt_prop_write_bytes(dt, &prop, raw, 4u);
        return;
    }

    if (!enabled || dt->size + 40u > dt->cap) {
        return;
    }

    for (uint32_t i = dt->size; i > chosen.end_off; i--) {
        dt->buf[i + 39u] = dt->buf[i - 1u];
    }
    dt->size += 40u;

    uint32_t nprops = dt_read32(dt->buf + chosen.node_off);
    dt_write32(dt->buf + chosen.node_off, nprops + 1u);

    uint8_t *p = dt->buf + chosen.end_off;
    dt_memzero(p, 40u);
    dt_memcpy(p, "debug-enabled", 13u);
    dt_write32(p + DT_PROP_NAME_LEN, 4u);
    dt_write32(p + DT_PROP_HDR_LEN, 1u);
}
