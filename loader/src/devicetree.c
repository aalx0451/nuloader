#include <devicetree.h>
#include <display.h>
#include <fs.h>
#include <hw_regs.h>
#include <mmio.h>
#include <timer.h>

#include <stdcountof.h>
#include <string.h>

constexpr uint32_t DT_PROP_NAME_LEN = 32u;
constexpr uint32_t DT_PROP_HDR_LEN = 36u;
constexpr uint32_t DT_NODE_HDR_LEN = 8u;
constexpr uint32_t DT_MAX_DEPTH = 64u;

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

static inline uint32_t rd32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
static inline void wr32(void *p, uint32_t v) { memcpy(p, &v, sizeof(v)); }

static bool dt_cstr_eq_n(const char *a, uint32_t max_a, const char *b, uint32_t b_len)
{
    uint32_t alen = 0u;
    while (alen < max_a && a[alen] != '\0')
        alen++;
    return alen == b_len && !memcmp(a, b, b_len);
}

static bool dt_parse_node_shallow(dt_tree_t *dt, uint32_t node_off, dt_node_info_t *out)
{
    if (node_off > dt->size || dt->size - node_off < DT_NODE_HDR_LEN)
        return false;

    uint32_t nprops = rd32(dt->buf + node_off);
    uint32_t nchildren = rd32(dt->buf + node_off + 4u);
    uint32_t cur = node_off + DT_NODE_HDR_LEN;

    for (uint32_t i = 0u; i < nprops; i++) {
        if (i + 1u == nprops && nchildren == 0u && dt->size >= DT_PROP_NAME_LEN &&
            cur == dt->size - DT_PROP_NAME_LEN) {
            // DeviceTree.bin omits the trailing 8 zero bytes of the final property (len=4, val=0)
            if (dt->size <= dt->cap && dt->cap - dt->size >= 8u) {
                memset_explicit(dt->buf + dt->size, 0, 8u);
                wr32(dt->buf + dt->size, 4u);
                dt->size += 8u;
            } else {
                cur += DT_PROP_NAME_LEN;
                break;
            }
        }
        if (cur > dt->size || dt->size - cur < DT_PROP_HDR_LEN)
            return false;

        uint32_t len = rd32(dt->buf + cur + DT_PROP_NAME_LEN) & 0x7fff'ffffu;
        uint32_t aligned = (len + 3u) & ~3u;
        if (aligned < len || aligned > dt->size - (cur + DT_PROP_HDR_LEN))
            return false;
        cur += DT_PROP_HDR_LEN + aligned;
    }

    *out = (dt_node_info_t){
        .node_off = node_off,
        .props_off = node_off + DT_NODE_HDR_LEN,
        .nprops = nprops,
        .nchildren = nchildren,
        .end_off = cur,
    };
    return true;
}

static bool dt_find_prop_in_node(dt_tree_t *dt,
                                 const dt_node_info_t *node,
                                 const char *name,
                                 dt_prop_info_t *out)
{
    uint32_t name_len = (uint32_t)strlen(name), cur = node->props_off;
    for (uint32_t i = 0u; i < node->nprops; i++) {
        if (cur > dt->size || dt->size - cur < DT_PROP_HDR_LEN)
            return false;

        uint32_t raw_len = rd32(dt->buf + cur + DT_PROP_NAME_LEN);
        uint32_t len = raw_len & 0x7fff'ffffu;
        uint32_t aligned = (len + 3u) & ~3u;
        if (aligned < len || aligned > dt->size - (cur + DT_PROP_HDR_LEN))
            return false;
        if (dt_cstr_eq_n((const char *)(dt->buf + cur), DT_PROP_NAME_LEN, name, name_len)) {
            *out = (dt_prop_info_t){.prop_off = cur, .len = len, .raw_len = raw_len};
            return true;
        }
        cur += DT_PROP_HDR_LEN + aligned;
    }
    return false;
}

static bool dt_skip_subtree_depth(dt_tree_t *dt,
                                  uint32_t node_off,
                                  uint32_t depth,
                                  uint32_t *out_next_off)
{
    if (depth >= DT_MAX_DEPTH)
        return false;
    dt_node_info_t info;
    if (!dt_parse_node_shallow(dt, node_off, &info))
        return false;
    uint32_t cur = info.end_off;
    for (uint32_t c = 0u; c < info.nchildren; c++)
        if (!dt_skip_subtree_depth(dt, cur, depth + 1u, &cur))
            return false;
    *out_next_off = cur;
    return true;
}

static bool dt_skip_subtree(dt_tree_t *dt, uint32_t node_off, uint32_t *out_next_off)
{
    return dt_skip_subtree_depth(dt, node_off, 0u, out_next_off);
}

static bool dt_find_node(dt_tree_t *dt, const char *path, dt_node_info_t *out)
{
    dt_node_info_t cur_node;
    if (!dt_parse_node_shallow(dt, 0u, &cur_node))
        return false;

    const char *p = path;
    while (*p == '/')
        p++;

    while (*p != '\0') {
        const char *seg = p;
        uint32_t seg_len = 0u;
        while (p[seg_len] != '\0' && p[seg_len] != '/')
            seg_len++;
        p += seg_len;
        while (*p == '/')
            p++;

        bool found = false;
        uint32_t child_off = cur_node.end_off;
        for (uint32_t c = 0u; c < cur_node.nchildren; c++) {
            dt_node_info_t child;
            if (!dt_parse_node_shallow(dt, child_off, &child))
                return false;
            dt_prop_info_t name_prop;
            if (dt_find_prop_in_node(dt, &child, "name", &name_prop) &&
                dt_cstr_eq_n((const char *)(dt->buf + name_prop.prop_off + DT_PROP_HDR_LEN),
                             name_prop.len,
                             seg,
                             seg_len)) {
                cur_node = child;
                found = true;
                break;
            }
            if (!dt_skip_subtree(dt, child_off, &child_off))
                return false;
        }
        if (!found)
            return false;
    }

    *out = cur_node;
    return true;
}

static bool dt_prop_is_zero(const dt_tree_t *dt, const dt_prop_info_t *prop)
{
    const uint8_t *val = dt->buf + prop->prop_off + DT_PROP_HDR_LEN;
    for (uint32_t i = 0u; i < prop->len; i++)
        if (val[i] != 0u)
            return false;
    return true;
}

static void dt_prop_write_bytes(dt_tree_t *dt,
                                const dt_prop_info_t *prop,
                                const void *data,
                                uint32_t data_len)
{
    uint8_t *dst = dt->buf + prop->prop_off + DT_PROP_HDR_LEN;
    uint32_t copy_len = (data_len < prop->len) ? data_len : prop->len;
    memset_explicit(dst, 0, prop->len);
    memcpy(dst, data, copy_len);
}

static void dt_set_bytes(dt_tree_t *dt,
                         const dt_node_info_t *node,
                         const char *name,
                         const void *data,
                         uint32_t len,
                         bool only_if_zero)
{
    dt_prop_info_t prop;
    if (!dt_find_prop_in_node(dt, node, name, &prop))
        return;
    if (only_if_zero && !dt_prop_is_zero(dt, &prop))
        return;
    dt_prop_write_bytes(dt, &prop, data, len);
}

static void dt_set_u32(dt_tree_t *dt,
                       const dt_node_info_t *node,
                       const char *name,
                       uint32_t val,
                       bool only_if_zero)
{
    dt_set_bytes(dt, node, name, &val, 4u, only_if_zero);
}

static void dt_set_u32_pair(dt_tree_t *dt,
                            const dt_node_info_t *node,
                            const char *name,
                            uint32_t a,
                            uint32_t b,
                            bool only_if_zero)
{
    uint32_t raw[2] = {a, b};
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
    if (!dt_find_prop_in_node(dt, node, name, &prop))
        return;
    if (only_if_zero && !dt_prop_is_zero(dt, &prop))
        return;
    uint8_t *dst = dt->buf + prop.prop_off + DT_PROP_HDR_LEN;
    memset_explicit(dst, 0, prop.len);
    uint32_t max_words = prop.len / 4u, n = (count < max_words) ? count : max_words;
    for (uint32_t i = 0u; i < n; i++)
        wr32(dst + i * 4u, vals[i]);
}

static void dt_set_str(dt_tree_t *dt,
                       const dt_node_info_t *node,
                       const char *name,
                       const char *str,
                       bool only_if_zero)
{
    dt_prop_info_t prop;
    if (!dt_find_prop_in_node(dt, node, name, &prop) || prop.len == 0u)
        return;
    if (only_if_zero && !dt_prop_is_zero(dt, &prop))
        return;
    uint8_t *dst = dt->buf + prop.prop_off + DT_PROP_HDR_LEN;
    uint32_t slen = (uint32_t)strlen(str);
    uint32_t copy_len = (slen < prop.len - 1u) ? slen : (prop.len - 1u);
    memset_explicit(dst, 0, prop.len);
    memcpy(dst, str, copy_len);
    dst[copy_len] = '\0';
}

static void dt_rename_prop(dt_tree_t *dt, const dt_prop_info_t *prop, const char *new_name)
{
    uint8_t *dst = dt->buf + prop->prop_off;
    size_t nlen = strlen(new_name);
    if (nlen >= DT_PROP_NAME_LEN)
        nlen = DT_PROP_NAME_LEN - 1u;
    memset_explicit(dst, 0, DT_PROP_NAME_LEN);
    memcpy(dst, new_name, nlen);
}

static void dt_hide_prop(dt_tree_t *dt, const dt_node_info_t *node, const char *name)
{
    dt_prop_info_t prop;
    if (dt_find_prop_in_node(dt, node, name, &prop))
        dt->buf[prop.prop_off] = '~';
}

static bool dt_set_from_syscfg(dt_tree_t *dt,
                               const dt_node_info_t *node,
                               const char *prop_name,
                               uint32_t tag,
                               bool hide_if_missing)
{
    dt_prop_info_t prop;
    if (!dt_find_prop_in_node(dt, node, prop_name, &prop))
        return false;

    const void *data = nullptr;
    uint32_t sz = 0u;
    if (!fs_syscfg_find(tag, &data, &sz) || data == nullptr || sz == 0u) {
        if (hide_if_missing && dt_prop_is_zero(dt, &prop))
            dt->buf[prop.prop_off] = '~';
        return false;
    }

    if (dt_prop_is_zero(dt, &prop))
        dt_prop_write_bytes(dt, &prop, data, sz);
    return true;
}

bool dt_init(dt_tree_t *dt, void *buf, uint32_t raw_size, uint32_t cap)
{
    if (dt == nullptr || buf == nullptr || raw_size > cap)
        return false;
    dt->buf = (uint8_t *)buf;
    dt->size = raw_size;
    dt->cap = cap;

    uint32_t end_off = 0u;
    return dt_skip_subtree(dt, 0u, &end_off);
}

bool dt_add_memory_map(dt_tree_t *dt, const char *name, uint32_t addr, uint32_t size)
{
    if (dt == nullptr || name == nullptr)
        return false;
    dt_node_info_t mmap;
    if (!dt_find_node(dt, "chosen/memory-map", &mmap))
        return false;

    uint32_t raw[2] = {addr, size};
    dt_prop_info_t prop;
    if (dt_find_prop_in_node(dt, &mmap, name, &prop)) {
        if (prop.len < (uint32_t)sizeof(raw))
            return false;
        dt_prop_write_bytes(dt, &prop, raw, (uint32_t)sizeof(raw));
        return true;
    }

    for (uint32_t idx = 0u; idx < 16u; idx++) {
        char slot_name[32] = "MemoryMapReserved-";
        size_t p = sizeof("MemoryMapReserved-") - 1u;
        if (idx >= 10u)
            slot_name[p++] = (char)('0' + (idx / 10u));
        slot_name[p++] = (char)('0' + (idx % 10u));
        slot_name[p] = '\0';

        if (dt_find_prop_in_node(dt, &mmap, slot_name, &prop) &&
            prop.len >= (uint32_t)sizeof(raw)) {
            dt_rename_prop(dt, &prop, name);
            dt_prop_write_bytes(dt, &prop, raw, (uint32_t)sizeof(raw));
            return true;
        }
    }
    return false;
}

static void dt_patch_chosen(dt_tree_t *dt, uint32_t v_rotate_deg, uint32_t v_scale)
{
    dt_node_info_t chosen;
    if (!dt_find_node(dt, "chosen", &chosen))
        return;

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
        uint64_t ecid = ((uint64_t)(lo & ((1u << 21) - 1u)) << 21) |
                        ((uint64_t)((lo >> 21u) & 0x1fu) << 16) |
                        ((uint64_t)((hi >> 2u) & 0xffu) << 8) |
                        ((uint64_t)((lo >> 26u) & 0x3fu) << 2) | (uint64_t)(hi & 0x3u);
        dt_set_u32_pair(
            dt, &chosen, "unique-chip-id", (uint32_t)ecid, (uint32_t)(ecid >> 32u), true);
        dt_set_u32_pair(dt, &chosen, "die-id", lo, hi, true);
    }

    if (!dt_set_from_syscfg(dt, &chosen, "software-behavior", 'SwBh', false)) {
        static constexpr uint32_t SW_BEHAVIOR[4] = {0x11u, 0u, 0u, 0u};
        dt_set_u32_array(
            dt, &chosen, "software-behavior", SW_BEHAVIOR, (uint32_t)countof(SW_BEHAVIOR), true);
    }
    dt_set_from_syscfg(dt, &chosen, "software-bundle-version", 'SBVr', false);
    dt_set_from_syscfg(dt, &chosen, "mac-address-wifi0", 'WMac', true);
    dt_set_from_syscfg(dt, &chosen, "mac-address-bluetooth0", 'BMac', true);
    dt_set_from_syscfg(dt, &chosen, "mac-address-ethernet0", 'EMac', true);

    uint64_t s = timer_ticks() ^ (((uint64_t)hi << 32) | lo) ^ 0x9e37'79b9'7f4a'7c15ull;
    if (s == 0ull)
        s = 1ull;
    uint8_t seed[64];
    for (uint32_t i = 0u; i < countof(seed); i++) {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        seed[i] = (uint8_t)(s >> 56);
    }
    seed[0] |= 1u; // guarantee non-zero seed so only_if_zero checks treat it as populated
    dt_set_bytes(dt, &chosen, "random-seed", seed, (uint32_t)sizeof(seed), true);

    dt_prop_info_t nvram;
    if (dt_find_prop_in_node(dt, &chosen, "nvram-proxy-data", &nvram) &&
        dt_prop_is_zero(dt, &nvram) && nvram.len >= 16u) {
        uint8_t *hdr = dt->buf + nvram.prop_off + DT_PROP_HDR_LEN;
        uint16_t blocks = (uint16_t)(nvram.len / 16u);
        hdr[0] = 0x7fu;
        hdr[2] = (uint8_t)blocks;
        hdr[3] = (uint8_t)(blocks >> 8);
        memcpy(hdr + 4u, "free", 4u);
        uint32_t sum = hdr[0];
        for (uint32_t i = 2u; i < 16u; i++)
            sum += hdr[i];
        while (sum > 0xffu)
            sum = (sum & 0xffu) + (sum >> 8);
        hdr[1] = (uint8_t)sum;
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
    return (mv < 600u) ? 0u : ((((mv - 600u) * 1000u) + 3124u) / 3125u);
}

static void dt_decode_voltage_bin(uint32_t bin, const uint32_t fallback[3], uint32_t out[3])
{
    if (bin == 0u) {
        memcpy(out, fallback, 12u);
        return;
    }
    for (uint32_t i = 0u; i < 3u; i++)
        out[i] = 875u + i * 100u + 25u * ((bin >> (6u - i * 3u)) & 7u);
}

static void dt_get_chip_voltages(uint32_t cpu_voltages[3], uint32_t soc_voltages[3])
{
    static constexpr uint32_t CPU_FALLBACK[3] = {1000u, 1150u, 1250u};
    static constexpr uint32_t SOC_FALLBACK[3] = {1000u, 1100u, 1200u};

    uint32_t f0 = mmio_read32(CHIPID_BASE + 0x00u);
    uint32_t f1 = mmio_read32(CHIPID_BASE + 0x04u);
    uint32_t cpu_bin = (uint32_t)(((((uint64_t)f1 << 32u) | (uint64_t)f0) >> 28u) & 0x1ffu);
    uint32_t soc_bin = (f1 >> 5u) & 0x1ffu;

    dt_decode_voltage_bin(cpu_bin, CPU_FALLBACK, cpu_voltages);
    dt_decode_voltage_bin(soc_bin, SOC_FALLBACK, soc_voltages);
}

static void dt_patch_pmgr_and_cpu(dt_tree_t *dt)
{
    dt_node_info_t n;
    if (dt_find_node(dt, "cpus/cpu0", &n)) {
        dt_set_u32(dt, &n, "bus-frequency", 0x0ee6'b280u, true);
        dt_set_u32(dt, &n, "clock-frequency", 0x3b9a'ca00u, true);
        dt_set_u32(dt, &n, "timebase-frequency", 0x016e'3600u, true);
        dt_set_u32(dt, &n, "fixed-frequency", 0x016e'3600u, true);
        dt_set_u32(dt, &n, "peripheral-frequency", 0x061d'8d40u, true);
        dt_set_u32(dt, &n, "memory-frequency", 0x17d7'8400u, true);
        dt_set_str(dt, &n, "state", "running", true);
    }

    if (dt_find_node(dt, "cpus/cpu1", &n)) {
        dt_set_u32(dt, &n, "reg", 1u, true);
        dt_set_u32(dt, &n, "bus-frequency", 0x0ee6'b280u, true);
        dt_set_u32(dt, &n, "clock-frequency", 0x3b9a'ca00u, true);
        dt_set_u32(dt, &n, "timebase-frequency", 0x016e'3600u, true);
        dt_set_str(dt, &n, "state", "waiting", true);
    }

    if (dt_find_node(dt, "arm-io", &n)) {
        uint32_t ecid_hi = mmio_read32(CHIPID_BASE + CHIPID_ECIDHI);
        uint32_t chip_rev = (((ecid_hi >> 13) & 0x7u) << 4) | ((ecid_hi >> 10) & 0x7u);
        dt_set_u32(dt, &n, "chip-revision", (chip_rev < 0x21u) ? 0x21u : chip_rev, true);
        dt_set_u32(dt, &n, "usbphy-frequency", 0x016e'3600u, true);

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
        dt_set_u32_array(
            dt, &n, "clock-frequencies", CLOCK_FREQS, (uint32_t)countof(CLOCK_FREQS), true);
    }

    uint32_t cpu_v[3] = {}, soc_v[3] = {};
    dt_get_chip_voltages(cpu_v, soc_v);

    bool has_vstates_pairs = false;
    if (dt_find_node(dt, "arm-io/pmgr", &n)) {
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
        if (dt_find_prop_in_node(dt, &n, "voltage-states1", &vs1_prop) && vs1_prop.len >= 24u) {
            has_vstates_pairs = true;
            uint32_t vs1[6] = {
                0x0002'0000u, cpu_v[0], 0x0001'0000u, cpu_v[1], 0x0001'0000u, cpu_v[2]};
            dt_set_u32_array(
                dt, &n, "cpu-clk-cfgs", CPU_CLK_CFGS_3, (uint32_t)countof(CPU_CLK_CFGS_3), false);
            dt_set_u32_array(dt, &n, "voltage-states1", vs1, (uint32_t)countof(vs1), false);
        } else {
            dt_set_u32_array(
                dt, &n, "cpu-clk-cfgs", CPU_CLK_CFGS_2, (uint32_t)countof(CPU_CLK_CFGS_2), false);
            dt_set_u32_array(dt,
                             &n,
                             "voltage-states1",
                             VOLTAGE_STATES1_3,
                             (uint32_t)countof(VOLTAGE_STATES1_3),
                             false);
        }

        dt_prop_info_t vs0_prop;
        if (dt_find_prop_in_node(dt, &n, "voltage-states0", &vs0_prop)) {
            if (vs0_prop.len >= 24u) {
                uint32_t vs0[6] = {3u, soc_v[0], 2u, soc_v[1], 1u, soc_v[2]};
                dt_set_u32_array(dt, &n, "voltage-states0", vs0, (uint32_t)countof(vs0), false);
            } else if (vs0_prop.len >= 16u) {
                uint32_t vs0[4] = {2u, soc_v[0], 1u, soc_v[2]};
                dt_set_u32_array(dt, &n, "voltage-states0", vs0, (uint32_t)countof(vs0), false);
            } else {
                dt_set_u32_array(dt,
                                 &n,
                                 "voltage-states0",
                                 VOLTAGE_STATES0_2,
                                 (uint32_t)countof(VOLTAGE_STATES0_2),
                                 false);
            }
        }

        dt_set_u32_array(
            dt, &n, "firmware-v-perf-states", FW_V_STATES, (uint32_t)countof(FW_V_STATES), true);
        dt_set_u32(dt, &n, "firmware-p-perf-state", 5u, true);
        dt_set_u32_array(
            dt, &n, "firmware-m-perf-states", FW_M_STATES, (uint32_t)countof(FW_M_STATES), true);
        dt_set_u32(dt, &n, "nominal-performance0", 1u, true);
        dt_set_u32(dt, &n, "nominal-performance1", 0x10000u, true);
        dt_set_u32_array(
            dt, &n, "bridge-settings", BRIDGE_SETTINGS, (uint32_t)countof(BRIDGE_SETTINGS), true);
    }

    if (dt_find_node(dt, "arm-io/dwi", &n)) {
        uint32_t buck2[3] = {
            d1946_buck_value(soc_v[0]),
            d1946_buck_value(soc_v[1]),
            d1946_buck_value(soc_v[2]),
        };
        dt_prop_info_t b2_prop;
        if (dt_find_prop_in_node(dt, &n, "voltages-buck2", &b2_prop) && b2_prop.len >= 12u) {
            dt_set_u32_array(dt, &n, "voltages-buck2", buck2, 3u, false);
        } else {
            uint32_t buck2_2[2] = {buck2[0], buck2[2]};
            dt_set_u32_array(dt, &n, "voltages-buck2", buck2_2, 2u, false);
        }

        uint32_t buck0[3] = {
            d1946_buck_value(cpu_v[0]),
            d1946_buck_value(has_vstates_pairs ? cpu_v[1] : cpu_v[2]),
            d1946_buck_value(has_vstates_pairs ? cpu_v[2] : cpu_v[0]),
        };
        dt_set_u32_array(dt, &n, "voltages-buck0", buck0, (uint32_t)countof(buck0), false);
    }

    if (dt_find_node(dt, "arm-io/otgphyctrl", &n))
        dt_set_u32(dt, &n, "phy-tuning-val", 0x0000'0f13u, true);
    if (dt_find_node(dt, "charger", &n))
        dt_set_u32(dt, &n, "boot-voltage", 0x0000'0faau, true);
}

static void dt_patch_syscfg_peripherals(dt_tree_t *dt)
{
    dt_node_info_t n;
    if (dt_find_node(dt, "product", &n)) {
        dt_set_from_syscfg(dt, &n, "device-color-legacy", 'ClrC', false);
        dt_set_from_syscfg(dt, &n, "device-colors", 'DClr', false);
        dt_prop_info_t prop;
        if (dt_set_from_syscfg(dt, &n, "primary-calibration-matrix", 'DPCl', false) &&
            dt_find_prop_in_node(dt, &n, "primary-calibration-matrix", &prop) && prop.len >= 4u) {
            uint8_t *p = dt->buf + prop.prop_off + DT_PROP_HDR_LEN;
            if (rd32(p) == 0x0100'0000u) {
                for (uint32_t off = 0u; off + 4u <= prop.len; off += 4u)
                    wr32(p + off, __builtin_bswap32(rd32(p + off)));
            }
        }
    }

    if (dt_find_node(dt, "arm-io/sdio", &n)) {
        dt_set_from_syscfg(dt, &n, "local-mac-address", 'WMac', false);
        dt_set_from_syscfg(dt, &n, "tx-calibration-2.4", 'W24G', false);
        dt_set_from_syscfg(dt, &n, "tx-calibration-5.0", 'W50G', false);
        dt_set_from_syscfg(dt, &n, "rx-calibration-2.4", 'W24R', false);
        dt_set_from_syscfg(dt, &n, "rx-calibration-5.0", 'W50R', false);
        dt_set_from_syscfg(dt, &n, "rx-calibration-temp", 'WRxT', false);
        dt_set_from_syscfg(dt, &n, "freq-group-2g-calibration", 'FG2G', false);
        dt_set_from_syscfg(dt, &n, "wireless-board-snum", 'WBSn', false);
        dt_set_from_syscfg(dt, &n, "wifi-calibration-msf", 'WCAL', false);
    }

    if (dt_find_node(dt, "arm-io/usb-complex/usb-device", &n)) {
        dt_set_from_syscfg(dt, &n, "host-mac-address", 'WMac', false);
        dt_set_from_syscfg(dt, &n, "device-mac-address", 'EMac', false);
    }

    if (dt_find_node(dt, "arm-io/uart3/bluetooth", &n)) {
        dt_set_from_syscfg(dt, &n, "local-mac-address", 'BMac', false);
        dt_set_from_syscfg(dt, &n, "bluetooth-tx-calibration", 'BTTx', true);
        dt_set_from_syscfg(dt, &n, "bluetooth-rx-calibration", 'BTRx', true);
    }

    if (dt_find_node(dt, "arm-io/spi1/multi-touch", &n))
        dt_set_from_syscfg(dt, &n, "multi-touch-calibration", 'MtCl', false);

    if (dt_find_node(dt, "arm-io/i2c1/prox", &n)) {
        dt_set_from_syscfg(dt, &n, "prox-bottom-calibration", 'PBCl', false);
        dt_set_from_syscfg(dt, &n, "prox-temp-base", 'PBTb', false);
        dt_set_from_syscfg(dt, &n, "prox-centerpoint-base", 'PBCb', false);
        dt_set_from_syscfg(dt, &n, "prox-calibration-blob", 'CPCl', false);
    }

    if (dt_find_node(dt, "arm-io/i2c2/als", &n)) {
        dt_set_from_syscfg(dt, &n, "backlight-leakage-channel0", 'ALC0', false);
        dt_set_from_syscfg(dt, &n, "backlight-leakage-channel1", 'ALC1', false);
        dt_set_from_syscfg(dt, &n, "alsCalibration", 'AlsC', false);
        dt_set_from_syscfg(dt, &n, "als-colorCfg", 'ClrC', false);
    }

    if (dt_find_node(dt, "arm-io/i2c2/gyro", &n)) {
        dt_set_from_syscfg(dt, &n, "low-temp-offset", 'LTGO', false);
        dt_set_from_syscfg(dt, &n, "high-temp-offset", 'HTGO', false);
        dt_set_from_syscfg(dt, &n, "gyro-sensitivity-calibration", 'GSCl', false);
        dt_set_from_syscfg(dt, &n, "gyro-temp-table", 'GYTT', false);
        dt_set_from_syscfg(dt, &n, "gyro-interrupt-calibration", 'GICl', false);
    }

    if (dt_find_node(dt, "arm-io/i2c2/accelerometer", &n)) {
        dt_set_from_syscfg(dt, &n, "low-temp-accel-offset", 'LTAO', false);
        dt_set_from_syscfg(dt, &n, "accel-sensitivity-calibration", 'ASCl', false);
    }

    if (dt_find_node(dt, "arm-io/isp", &n)) {
        dt_set_from_syscfg(dt, &n, "camera-calibration", 'CmCl', false);
        uint8_t nobc[4] = {};
        if (fs_syscfg_copy('NoBC', nobc, 4u) == 4u && (rd32(nobc) & 1u))
            dt_hide_prop(dt, &n, "camera-rear");
    }

    if (dt_find_node(dt, "baseband", &n)) {
        dt_set_from_syscfg(dt, &n, "battery-id", 'Batt', false);
        dt_set_from_syscfg(dt, &n, "region-sku", 'RSKU', false);
    }

    if (dt_find_node(dt, "charger", &n)) {
        dt_set_from_syscfg(dt, &n, "battery-id", 'Batt', false);
        dt_set_u32(dt, &n, "usb-input-limit-max", 2100u, true);
    }
}

static void dt_patch_display(dt_tree_t *dt)
{
    display_panel_info_t pinfo;
    bool has_panel = display_get_panel_info(&pinfo);
    uint32_t panel_id = has_panel ? pinfo.panel_id : 0xa1e3'0cc9u;

    dt_node_info_t n;
    if (dt_find_node(dt, "arm-io/clcd", &n)) {
        dt_set_u32(dt, &n, "dot-pitch", has_panel ? pinfo.dot_pitch : 0x84u, !has_panel);
        if (has_panel)
            dt_set_u32(dt, &n, "display-default-color", pinfo.default_color, false);
    }

    if (dt_find_node(dt, "arm-io/mipi-dsim/lcd", &n)) {
        dt_set_u32(dt, &n, "lcd-panel-id", panel_id, !has_panel);
        if (has_panel) {
            dt_set_bytes(dt, &n, "raw-panel-id", pinfo.raw_panel_id, 15u, false);
        } else {
            static constexpr uint32_t RAW_PANEL_ID[4] = {0x09c9'e3a1u, 0u, 0u, 0x1064u};
            dt_set_u32_array(
                dt, &n, "raw-panel-id", RAW_PANEL_ID, (uint32_t)countof(RAW_PANEL_ID), true);
        }
    }

    if (dt_find_node(dt, "backlight", &n)) {
        if (has_panel)
            dt_set_u32(dt, &n, "display-backlight-calibration", pinfo.backlight_cal, false);
        dt_prop_info_t bl_id;
        if (dt_find_prop_in_node(dt, &n, "backlight-id", &bl_id) && bl_id.len >= 4u &&
            rd32(dt->buf + bl_id.prop_off + DT_PROP_HDR_LEN) == 0xffff'ffffu) {
            uint32_t raw = (panel_id >> 8) & 0xffu;
            dt_prop_write_bytes(dt, &bl_id, &raw, 4u);
        }
    }
}

static void dt_patch_nand(dt_tree_t *dt)
{
    dt_node_info_t disk;
    if (!dt_find_node(dt, "arm-io/flash-controller0/disk", &disk))
        return;

    uint32_t readid = fs_nand_readid();
    dt_set_u32(dt, &disk, "device-readid", (readid != 0u) ? readid : 0x8294'4d45u, true);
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
    if (dt == nullptr || img == nullptr)
        return false;
    dt_node_info_t node;
    if (dt_find_node(dt, "/", &node)) {
        dt_set_str(dt, &node, "platform-name", "s5l8940x", true);
        dt_set_u32(dt, &node, "clock-frequency", 0x0ee6'b280u, true);
        if (!dt_set_from_syscfg(dt, &node, "serial-number", 'SrNm', false))
            dt_set_str(dt, &node, "serial-number", "000000000000", true);
        if (!dt_set_from_syscfg(dt, &node, "mlb-serial-number", 'MLB#', false))
            dt_set_str(dt, &node, "mlb-serial-number", "00000000000000000", true);
        if (!dt_set_from_syscfg(dt, &node, "model-number", 'Mod#', false))
            dt_set_str(dt, &node, "model-number", "MC775", true);
        dt_set_from_syscfg(dt, &node, "regulatory-model-number", 'RMd#', true);
        if (!dt_set_from_syscfg(dt, &node, "config-number", 'CFG#', false))
            dt_set_str(dt, &node, "config-number", "K94-RISA/*/*/0001/RAMP", true);
        if (!dt_set_from_syscfg(dt, &node, "region-info", 'Regn', false))
            dt_set_str(dt, &node, "region-info", "E/A", true);
        dt_set_from_syscfg(dt, &node, "local-mac-address", 'EMac', false);
    }

    if (dt_find_node(dt, "vram", &node))
        dt_set_u32_pair(dt, &node, "reg", vram_addr, vram_size, false);
    if (dt_find_node(dt, "pram", &node))
        dt_set_u32_pair(dt, &node, "reg", pram_addr, pram_size, false);

    for (uint32_t i = 0u; i < img->seg_count; i++) {
        char mm_name[32] = "Kernel-";
        size_t p = sizeof("Kernel-") - 1u;
        for (uint32_t k = 0u; k < 16u && img->segs[i].name[k] != '\0' && p + 1u < sizeof(mm_name);
             k++)
            mm_name[p++] = img->segs[i].name[k];
        mm_name[p] = '\0';
        if (!dt_add_memory_map(dt, mm_name, img->segs[i].paddr, img->segs[i].size))
            return false;
    }

    dt_patch_chosen(dt, v_rotate_deg, v_scale);
    dt_patch_pmgr_and_cpu(dt);
    dt_patch_syscfg_peripherals(dt);
    dt_patch_nand(dt);
    dt_patch_display(dt);
    return true;
}

void dt_set_root_ticket_hash(dt_tree_t *dt, const uint8_t hash[20])
{
    dt_node_info_t chosen;
    if (dt != nullptr && hash != nullptr && dt_find_node(dt, "chosen", &chosen))
        dt_set_bytes(dt, &chosen, "root-ticket-hash", hash, 20u, false);
}

void dt_set_debug_enabled(dt_tree_t *dt, bool enabled)
{
    if (dt == nullptr)
        return;
    dt_node_info_t chosen;
    if (!dt_find_node(dt, "chosen", &chosen))
        return;

    dt_prop_info_t prop;
    if (dt_find_prop_in_node(dt, &chosen, "debug-enabled", &prop)) {
        uint32_t raw = enabled ? 1u : 0u;
        dt_prop_write_bytes(dt, &prop, &raw, 4u);
        return;
    }

    if (!enabled || dt->size > dt->cap || dt->cap - dt->size < 40u)
        return;

    memmove(dt->buf + chosen.end_off + 40u, dt->buf + chosen.end_off, dt->size - chosen.end_off);
    dt->size += 40u;
    wr32(dt->buf + chosen.node_off, rd32(dt->buf + chosen.node_off) + 1u);

    uint8_t *p = dt->buf + chosen.end_off;
    memset_explicit(p, 0, 40u);
    memcpy(p, "debug-enabled", 13u);
    wr32(p + DT_PROP_NAME_LEN, 4u);
    wr32(p + DT_PROP_HDR_LEN, 1u);
}
