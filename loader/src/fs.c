#include <fs.h>
#include <hw_regs.h>
#include <mmio.h>
#include <mmu.h>
#include <pmgr.h>
#include <timer.h>

#include <stdcountof.h>
#include <stddefer.h>
#include <string.h>

constexpr uint32_t NAND_NUM_BUSES = 2u;
constexpr uint32_t NAND_CES_PER_BUS = 4u;
constexpr uint32_t NAND_NUM_CES = 8u;
constexpr uint32_t NAND_BANKS_PER_CE = 2u;
constexpr uint32_t NAND_NUM_BANKS = NAND_NUM_CES * NAND_BANKS_PER_CE;
constexpr uint32_t NAND_BLOCKS_PER_CE = 4096u;
constexpr uint32_t NAND_PAGES_PER_BLOCK = 256u;
constexpr uint32_t NAND_PAGE_BYTES = 8192u;
constexpr uint32_t NAND_PAGE_WORDS = NAND_PAGE_BYTES / 4u;
constexpr uint32_t NAND_VALID_META_BYTES = 10u;
constexpr uint32_t NAND_BOOTPAGE_BYTES = 1536u;
constexpr uint32_t NAND_TIMEOUT_US = 200'000u;

constexpr uint32_t NAND_IF_CTRL_NORMAL = 0x0002'3121u;
constexpr uint32_t NAND_FMI_CFG_NORMAL = 0x0000'00f5u;
constexpr uint32_t NAND_FMI_SIZE_NORMAL = 0x1454'0008u;
constexpr uint32_t NAND_ECC_CON1_NORMAL = 0x801e'0f00u;

constexpr uint32_t NAND_FMI_CFG_BOOTPAGE = 0x0000'00f0u;
constexpr uint32_t NAND_FMI_SIZE_BOOT = 0x0002'0001u;
constexpr uint32_t NAND_ECC_CON1_BOOT = 0x001e'0000u;

constexpr uint32_t FMI_READ_OK = 0u;
constexpr uint32_t FMI_READ_BLANK = 1u;
constexpr uint32_t FMI_READ_ERR = 2u;

constexpr uint32_t VFL_PAGES_PER_VB = NAND_PAGES_PER_BLOCK * NAND_NUM_BANKS;
constexpr uint32_t MAX_VBS = 4096u;
constexpr uint32_t MAX_INDEX_PAGES = 4096u;
constexpr uint32_t YAFTL_OV_CAP = 131072u;
constexpr uint32_t IDX_CACHE_SLOTS = 4u;
constexpr uint32_t LPN_CACHE_SLOTS = 16u;
constexpr uint32_t LWVM_MAX_CHUNKS = 1024u;
constexpr uint32_t HFS_MAX_EXTENTS = 8u;
constexpr uint32_t HFS_SYMLINK_MAX_DEPTH = 8u;

constexpr uint32_t HFS_VOL_ATTR_JOURNALED = 1u << 13;
constexpr uint32_t HFS_JIB_IN_FS = 1u << 0;
constexpr uint32_t HFS_JIB_OTHER_DEV = 1u << 1;
constexpr uint32_t HFS_JIB_NEED_INIT = 1u << 2;

constexpr uint32_t JNL_HDR_MAGIC = 0x4a4e'4c78u;
constexpr uint32_t JNL_ENDIAN_MAGIC = 0x1234'5678u;
constexpr uint32_t BLHDR_CHECK_CHECKSUMS = 1u << 0;
constexpr uint32_t JNL_MAX_BLKS = 2048u;
constexpr uint32_t JNL_POOL_SIZE = 2u * 1024u * 1024u;
constexpr uint32_t JNL_BLHDR_CAP = 8192u;
constexpr uint32_t JNL_TMP_CAP = 65536u;

constexpr uint32_t SYSCFG_MAX_SIZE = 0x4000u;
constexpr uint32_t SYSCFG_HDR_SIZE = 24u;
constexpr uint32_t SYSCFG_ENTRY_SIZE = 20u;

static constexpr uint8_t LWVM_V2_UUID[16] = {
    0x6au,
    0x90u,
    0x88u,
    0xcfu,
    0x8au,
    0xfdu,
    0x63u,
    0x0au,
    0xe3u,
    0x51u,
    0xe2u,
    0x48u,
    0x87u,
    0xe0u,
    0xb9u,
    0x8bu,
};

typedef enum : uint32_t {
    DATA_AES_DEF_CBC_LBA = 0u,
    DATA_AES_DEF_CBC_PPN = 1u,
    DATA_AES_DEF_ECB = 2u,
    DATA_AES_WHT_CBC_LBA = 3u,
    DATA_AES_WHT_CBC_PPN = 4u,
    DATA_AES_WHT_ECB = 5u,
    DATA_AES_RAW = 6u,
    DATA_AES_COUNT = 7u,
} data_aes_mode_t;

typedef union {
    uint32_t w[NAND_PAGE_WORDS];
    uint8_t b[NAND_PAGE_BYTES];
} page_buf_t;

typedef struct {
    uint32_t next_phys;
    uint32_t ctrl;
    uint32_t buf_phys;
    uint32_t len;
    uint32_t pad[4];
} cdma_desc_t;

typedef struct {
    page_buf_t scratch[2];
    uint8_t meta[64];
    cdma_desc_t cdma_rings[2][2];
    page_buf_t idx_cache[IDX_CACHE_SLOTS];
    page_buf_t lpn_cache[LPN_CACHE_SLOTS];
} dma_arena_t;

static_assert(sizeof(page_buf_t) % 64u == 0u);
static_assert(sizeof(cdma_desc_t[2][2]) % 64u == 0u);

typedef struct {
    uint32_t vb;
    uint32_t age;
} vb_scan_t;

typedef struct {
    uint64_t off;
    uint32_t size;
    uint32_t pool_off;
} jnl_blk_t;

typedef struct {
    uint64_t size;
    fs_extent_t extents[HFS_MAX_EXTENTS];
    uint32_t id;
    uint32_t valence;
    uint32_t total_blocks;
    fs_entry_type_t type;
    uint16_t mode;
    uint16_t pad;
    uint32_t pad2;
} hfs_entry_t;

typedef struct {
    hfs_entry_t fork;
    uint32_t root_node;
    uint32_t node_size;
    uint32_t cached_node;
    uint32_t pad;
    uint8_t buf[NAND_PAGE_BYTES];
} hfs_btree_t;

typedef struct {
    const char *name;
    uint32_t pid;
    uint32_t len;
} hfs_cat_key_t;

typedef struct {
    uint32_t file_id;
    uint32_t file_blk;
} hfs_ext_key_t;

[[gnu::section(".noinit")]] static uint32_t g_dma_raw[(sizeof(dma_arena_t) + 64u) / 4u];
static dma_arena_t *g_dma;
static const page_buf_t g_zero_page = {};

static uint32_t g_idx_cache_no[IDX_CACHE_SLOTS];
static uint32_t g_idx_cache_age[IDX_CACHE_SLOTS];
static uint32_t g_idx_cache_lru[IDX_CACHE_SLOTS];
static uint32_t g_idx_lru_clock;

static uint32_t g_lpn_cache_lpn[LPN_CACHE_SLOTS];
static uint32_t g_lpn_cache_lru[LPN_CACHE_SLOTS];
static uint32_t g_lpn_lru_clock;

[[gnu::section(".noinit")]] static uint8_t g_aes_sbox[256];
[[gnu::section(".noinit")]] static uint8_t g_aes_inv_sbox[256];
[[gnu::section(".noinit")]] static uint32_t g_aes_td0[256];
[[gnu::section(".noinit")]] static uint32_t g_aes_drk_whiten[44];
[[gnu::section(".noinit")]] static uint32_t g_aes_drk_default[44];
static int32_t g_data_aes_mode = -1;

[[gnu::section(".noinit")]] static uint32_t g_whiten_tbl[256];
static bool g_ce_split_mode;
static uint32_t g_nand_readid;

[[gnu::section(".noinit")]] static uint8_t g_ptab[NAND_BOOTPAGE_BYTES];
static uint32_t g_fsys_blk_off;
static uint32_t g_fsys_blk_depth;
static uint32_t g_fsys_width = NAND_NUM_CES;
static uint16_t g_ptab_spare_cnt;
static uint16_t g_ptab_subst_cnt;
static bool g_has_cemetery;

[[gnu::section(".noinit")]] static uint8_t g_vfl_cxt[NAND_NUM_CES][2048];
[[gnu::section(".noinit")]] static uint16_t g_vfl_remap[NAND_NUM_CES][NAND_BLOCKS_PER_CE];
static uint32_t g_vfl_data_vbs;
static uint32_t g_vfl_good_blks_per_plane;

static uint32_t g_yaftl_max_lpn;
static uint32_t g_yaftl_found_idx_pages;
static uint32_t g_yaftl_open_vbs;
[[gnu::section(".noinit")]] static uint32_t g_toc_vpn[MAX_INDEX_PAGES];
[[gnu::section(".noinit")]] static uint32_t g_toc_age[MAX_INDEX_PAGES];
[[gnu::section(".noinit")]] static uint16_t g_data_vb_list[MAX_VBS];
[[gnu::section(".noinit")]] static uint32_t g_ov_lpn[YAFTL_OV_CAP];
[[gnu::section(".noinit")]] static uint32_t g_ov_vpn[YAFTL_OV_CAP];
[[gnu::section(".noinit")]] static uint32_t g_ov_age[YAFTL_OV_CAP];
static uint32_t g_ov_cnt;
static bool g_ov_overflow;

static uint64_t g_lwvm_part_size;
static uint32_t g_lwvm_chunk_bits = 26u;
[[gnu::section(".noinit")]] static uint16_t g_lwvm_part_chunks[LWVM_MAX_CHUNKS];
static uint32_t g_lwvm_num_part_chunks;

[[gnu::section(".noinit")]] static jnl_blk_t g_jnl_blks[JNL_MAX_BLKS];
[[gnu::section(".noinit")]] static uint8_t g_jnl_pool[JNL_POOL_SIZE];
static uint32_t g_jnl_blk_cnt;
static uint32_t g_jnl_pool_used;
static uint64_t g_jnl_min_off;
static uint64_t g_jnl_max_end;
[[gnu::section(".noinit")]] static uint8_t g_jnl_blhdr_buf[JNL_BLHDR_CAP];
[[gnu::section(".noinit")]] static uint8_t g_jnl_tmp_blk[JNL_TMP_CAP];

static uint32_t g_hfs_block_size = 8192u;
static uint8_t g_hfs_key_cmp = 0xcfu;
[[gnu::section(".noinit")]] static hfs_btree_t g_hfs_ext;
[[gnu::section(".noinit")]] static hfs_btree_t g_hfs_cat;
static char g_hfs_vol_name[64];
[[gnu::section(".noinit")]] static char g_path_work[512];
static bool g_fs_ready;

[[gnu::section(".noinit")]] static uint8_t g_syscfg_buf[SYSCFG_MAX_SIZE];
static uint32_t g_syscfg_len;
static uint32_t g_syscfg_keys;
static bool g_syscfg_loaded;
static fs_syscfg_diag_t g_syscfg_diag;

static inline uint16_t le16(const void *p)
{
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
static inline uint32_t le32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
static inline uint64_t le64(const void *p)
{
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
static inline uint16_t be16(const void *p) { return __builtin_bswap16(le16(p)); }
static inline uint32_t be32(const void *p) { return __builtin_bswap32(le32(p)); }
static inline uint64_t be64(const void *p) { return __builtin_bswap64(le64(p)); }
static inline void wr32(void *p, uint32_t v) { memcpy(p, &v, sizeof(v)); }

static uint16_t fletcher16(const uint8_t *data, uint32_t len)
{
    uint32_t c0 = 0xffu, c1 = 0xffu;
    for (uint32_t i = 0u; i < len; i++) {
        c0 = (c0 + data[i]) % 255u;
        c1 = (c1 + c0) % 255u;
    }
    return (uint16_t)(c0 | (c1 << 8));
}

// fast aes-128
static inline uint8_t gf_xtime(uint8_t x)
{
    return (uint8_t)(((uint32_t)x << 1) ^ ((x & 0x80u) ? 0x1bu : 0x00u));
}

static inline uint8_t rotl8(uint8_t x, uint32_t s)
{
    return (uint8_t)(((uint32_t)x << s) | ((uint32_t)x >> (8u - s)));
}

static inline uint32_t rotl32(uint32_t x, uint32_t n) { return (x << n) | (x >> (32u - n)); }

static uint32_t inv_mix_col_word(uint32_t w)
{
    uint8_t a0 = (uint8_t)w, a1 = (uint8_t)(w >> 8), a2 = (uint8_t)(w >> 16),
            a3 = (uint8_t)(w >> 24);
    uint8_t u = gf_xtime(gf_xtime(a0 ^ a2)), v = gf_xtime(gf_xtime(a1 ^ a3));
    a0 ^= u;
    a1 ^= v;
    a2 ^= u;
    a3 ^= v;
    uint8_t tm = a0 ^ a1 ^ a2 ^ a3;
    return (uint32_t)(a0 ^ tm ^ gf_xtime(a0 ^ a1)) |
           ((uint32_t)(a1 ^ tm ^ gf_xtime(a1 ^ a2)) << 8) |
           ((uint32_t)(a2 ^ tm ^ gf_xtime(a2 ^ a3)) << 16) |
           ((uint32_t)(a3 ^ tm ^ gf_xtime(a3 ^ a0)) << 24);
}

static void aes_expand_dec_key(const uint8_t key[16], uint32_t drk[44])
{
    for (uint32_t i = 0u; i < 4u; i++)
        drk[i] = le32(key + i * 4u);
    uint32_t rcon = 1u;
    for (uint32_t i = 4u; i < 44u; i++) {
        uint32_t t = drk[i - 1u];
        if ((i & 3u) == 0u) {
            t = ((uint32_t)g_aes_sbox[(t >> 8) & 0xffu]) |
                ((uint32_t)g_aes_sbox[(t >> 16) & 0xffu] << 8) |
                ((uint32_t)g_aes_sbox[t >> 24] << 16) | ((uint32_t)g_aes_sbox[t & 0xffu] << 24);
            t ^= rcon;
            rcon = gf_xtime((uint8_t)rcon);
        }
        drk[i] = drk[i - 4u] ^ t;
    }
    for (uint32_t i = 4u; i < 40u; i++)
        drk[i] = inv_mix_col_word(drk[i]);
}

static void aes_init()
{
    static constexpr uint8_t NAND_WHITENING_KEY[16] = {
        0x92u,
        0xa7u,
        0x42u,
        0xabu,
        0x08u,
        0xc9u,
        0x69u,
        0xbfu,
        0x00u,
        0x6cu,
        0x94u,
        0x12u,
        0xd3u,
        0xccu,
        0x79u,
        0xa5u,
    };
    static constexpr uint8_t NAND_DEFAULT_KEY[16] = {
        0xf6u,
        0x5du,
        0xaeu,
        0x95u,
        0x0eu,
        0x90u,
        0x6cu,
        0x42u,
        0xb2u,
        0x54u,
        0xccu,
        0x58u,
        0xfcu,
        0x78u,
        0xeeu,
        0xceu,
    };

    uint8_t p = 1u, q = 1u;
    g_aes_sbox[0] = 0x63u;
    g_aes_inv_sbox[0x63u] = 0u;
    do {
        p ^= gf_xtime(p);
        q ^= (uint8_t)(q << 1);
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80u)
            q ^= 0x09u;
        uint8_t s = (uint8_t)((uint32_t)q ^ rotl8(q, 1u) ^ rotl8(q, 2u) ^ rotl8(q, 3u) ^
                              rotl8(q, 4u) ^ 0x63u);
        g_aes_sbox[p] = s;
        g_aes_inv_sbox[s] = p;
    } while (p != 1u);

    for (uint32_t i = 0u; i < countof(g_aes_td0); i++)
        g_aes_td0[i] = inv_mix_col_word(g_aes_inv_sbox[i]);

    aes_expand_dec_key(NAND_WHITENING_KEY, g_aes_drk_whiten);
    aes_expand_dec_key(NAND_DEFAULT_KEY, g_aes_drk_default);
}

#define AES_DEC_ROUND(o0, o1, o2, o3, i0, i1, i2, i3, rk)                                          \
    do {                                                                                           \
        o0 = td0[i0 & 0xffu] ^ rotl32(td0[(i3 >> 8) & 0xffu], 8u) ^                                \
             rotl32(td0[(i2 >> 16) & 0xffu], 16u) ^ rotl32(td0[i1 >> 24], 24u) ^ (rk)[0];          \
        o1 = td0[i1 & 0xffu] ^ rotl32(td0[(i0 >> 8) & 0xffu], 8u) ^                                \
             rotl32(td0[(i3 >> 16) & 0xffu], 16u) ^ rotl32(td0[i2 >> 24], 24u) ^ (rk)[1];          \
        o2 = td0[i2 & 0xffu] ^ rotl32(td0[(i1 >> 8) & 0xffu], 8u) ^                                \
             rotl32(td0[(i0 >> 16) & 0xffu], 16u) ^ rotl32(td0[i3 >> 24], 24u) ^ (rk)[2];          \
        o3 = td0[i3 & 0xffu] ^ rotl32(td0[(i2 >> 8) & 0xffu], 8u) ^                                \
             rotl32(td0[(i1 >> 16) & 0xffu], 16u) ^ rotl32(td0[i0 >> 24], 24u) ^ (rk)[3];          \
    } while (0)

[[gnu::always_inline]] static inline void aes128_dec_block_words(uint32_t c0,
                                                                 uint32_t c1,
                                                                 uint32_t c2,
                                                                 uint32_t c3,
                                                                 uint32_t *o0,
                                                                 uint32_t *o1,
                                                                 uint32_t *o2,
                                                                 uint32_t *o3,
                                                                 const uint32_t drk[44])
{
    const uint32_t *td0 = g_aes_td0;
    const uint8_t *isbox = g_aes_inv_sbox;

    uint32_t s0 = c0 ^ drk[40], s1 = c1 ^ drk[41], s2 = c2 ^ drk[42], s3 = c3 ^ drk[43];
    uint32_t t0, t1, t2, t3;

    AES_DEC_ROUND(t0, t1, t2, t3, s0, s1, s2, s3, drk + 36);
    AES_DEC_ROUND(s0, s1, s2, s3, t0, t1, t2, t3, drk + 32);
    AES_DEC_ROUND(t0, t1, t2, t3, s0, s1, s2, s3, drk + 28);
    AES_DEC_ROUND(s0, s1, s2, s3, t0, t1, t2, t3, drk + 24);
    AES_DEC_ROUND(t0, t1, t2, t3, s0, s1, s2, s3, drk + 20);
    AES_DEC_ROUND(s0, s1, s2, s3, t0, t1, t2, t3, drk + 16);
    AES_DEC_ROUND(t0, t1, t2, t3, s0, s1, s2, s3, drk + 12);
    AES_DEC_ROUND(s0, s1, s2, s3, t0, t1, t2, t3, drk + 8);
    AES_DEC_ROUND(t0, t1, t2, t3, s0, s1, s2, s3, drk + 4);

    *o0 = ((uint32_t)isbox[t0 & 0xffu] | ((uint32_t)isbox[(t3 >> 8) & 0xffu] << 8) |
           ((uint32_t)isbox[(t2 >> 16) & 0xffu] << 16) | ((uint32_t)isbox[t1 >> 24] << 24)) ^
          drk[0];
    *o1 = ((uint32_t)isbox[t1 & 0xffu] | ((uint32_t)isbox[(t0 >> 8) & 0xffu] << 8) |
           ((uint32_t)isbox[(t3 >> 16) & 0xffu] << 16) | ((uint32_t)isbox[t2 >> 24] << 24)) ^
          drk[1];
    *o2 = ((uint32_t)isbox[t2 & 0xffu] | ((uint32_t)isbox[(t1 >> 8) & 0xffu] << 8) |
           ((uint32_t)isbox[(t0 >> 16) & 0xffu] << 16) | ((uint32_t)isbox[t3 >> 24] << 24)) ^
          drk[2];
    *o3 = ((uint32_t)isbox[t3 & 0xffu] | ((uint32_t)isbox[(t2 >> 8) & 0xffu] << 8) |
           ((uint32_t)isbox[(t1 >> 16) & 0xffu] << 16) | ((uint32_t)isbox[t0 >> 24] << 24)) ^
          drk[3];
}

#undef AES_DEC_ROUND

[[gnu::noinline]] static void decrypt_data_words_with_key(uint32_t *words,
                                                          uint32_t num_words,
                                                          uint32_t iv_seed,
                                                          bool cbc,
                                                          const uint32_t drk[44])
{
    if (!cbc) {
        for (uint32_t i = 0u; i < num_words; i += 4u) {
            uint32_t o0, o1, o2, o3;
            aes128_dec_block_words(
                words[i], words[i + 1u], words[i + 2u], words[i + 3u], &o0, &o1, &o2, &o3, drk);
            words[i] = o0;
            words[i + 1u] = o1;
            words[i + 2u] = o2;
            words[i + 3u] = o3;
        }
        return;
    }

    uint32_t p0 = (iv_seed & 1u) ? ((iv_seed >> 1) ^ 0x8000'0061u) : (iv_seed >> 1);
    uint32_t p1 = (p0 & 1u) ? ((p0 >> 1) ^ 0x8000'0061u) : (p0 >> 1);
    uint32_t p2 = (p1 & 1u) ? ((p1 >> 1) ^ 0x8000'0061u) : (p1 >> 1);
    uint32_t p3 = (p2 & 1u) ? ((p2 >> 1) ^ 0x8000'0061u) : (p2 >> 1);

    for (uint32_t i = 0u; i < num_words; i += 4u) {
        uint32_t c0 = words[i], c1 = words[i + 1u], c2 = words[i + 2u], c3 = words[i + 3u];
        uint32_t o0, o1, o2, o3;
        aes128_dec_block_words(c0, c1, c2, c3, &o0, &o1, &o2, &o3, drk);
        words[i] = o0 ^ p0;
        words[i + 1u] = o1 ^ p1;
        words[i + 2u] = o2 ^ p2;
        words[i + 3u] = o3 ^ p3;
        p0 = c0;
        p1 = c1;
        p2 = c2;
        p3 = c3;
    }
}

static void decrypt_data_words(uint32_t *words,
                               uint32_t num_words,
                               uint32_t nand_page,
                               uint32_t lpn,
                               data_aes_mode_t mode)
{
    if (mode >= DATA_AES_RAW)
        return;
    const uint32_t *drk = (mode >= DATA_AES_WHT_CBC_LBA) ? g_aes_drk_whiten : g_aes_drk_default;
    uint32_t sub = (uint32_t)mode % 3u;
    decrypt_data_words_with_key(words, num_words, (sub == 0u) ? lpn : nand_page, sub != 2u, drk);
}

// fmi, cdma
static inline uintptr_t fmi_base(uint32_t bus) { return (bus == 0u) ? FMI0_BASE : FMI1_BASE; }

static void fmi_ce_map(uint32_t ce, uint32_t *out_bus, uint32_t *out_pin)
{
    *out_bus = g_ce_split_mode ? (ce >> 2) : (ce & 1u);
    *out_pin = g_ce_split_mode ? (ce & 3u) : (ce >> 1);
}

static void whiten_meta_init()
{
    // Closed-form composition of 763 steps of s = s * 1664525u + 1013904223u mod 2^32.
    constexpr uint32_t WHITEN_A = 0xf80a'47f5u;
    constexpr uint32_t WHITEN_C = 0x72bc'ee21u;
    uint32_t s = 0x50f4'546au;
    for (uint32_t i = 0u; i < countof(g_whiten_tbl); i++) {
        s = s * WHITEN_A + WHITEN_C;
        g_whiten_tbl[i] = s;
    }
}

static void cdma_prep_rx(uint32_t bus, bool is_data, void *buf, uint32_t len)
{
    uint32_t req_id = bus * 2u + (is_data ? 0u : 1u);
    uint32_t dma_ch = 5u + req_id;
    uintptr_t ch_base = CDMA_BASE + (uintptr_t)dma_ch * CDMA_CH_STRIDE;
    cdma_desc_t *ring = g_dma->cdma_rings[is_data ? 0u : 1u];

    mmu_dcache_invalidate_range(buf, (len + 63u) & ~63u);

    ring[0].next_phys = (uint32_t)(uintptr_t)&ring[1];
    ring[0].ctrl = 0x0200'0103u;
    ring[0].buf_phys = (uint32_t)(uintptr_t)buf;
    ring[0].len = len;
    ring[1].next_phys = 0u;
    ring[1].ctrl = 0u;
    ring[1].buf_phys = 0u;
    ring[1].len = 0u;
    mmu_dcache_clean_range(ring, (uint32_t)sizeof(g_dma->cdma_rings[0]));

    mmio_write32(CDMA_BASE + CDMA_REG_CLK_EN, 1u << dma_ch);
    mmio_write32(ch_base + CDMA_CH_CSR, 2u);
}

static void cdma_kick_rx(uintptr_t fmi, uint32_t bus, bool is_data, uint32_t len)
{
    uint32_t req_id = bus * 2u + (is_data ? 0u : 1u);
    uint32_t dma_ch = 5u + req_id;
    uintptr_t ch_base = CDMA_BASE + (uintptr_t)dma_ch * CDMA_CH_STRIDE;
    cdma_desc_t *ring = g_dma->cdma_rings[is_data ? 0u : 1u];

    mmio_write32(ch_base + CDMA_CH_CFG, ((req_id & 0x3fu) << 16) | (is_data ? 0x38u : 0x00u));
    mmio_write32(ch_base + CDMA_CH_FIFO,
                 (uint32_t)(fmi + (is_data ? FMI_REG_DATA_BUF : FMI_REG_META_FIFO)));
    mmio_write32(ch_base + CDMA_CH_CNT, len);
    mmio_write32(ch_base + CDMA_CH_DESC, (uint32_t)(uintptr_t)&ring[0]);
    mmio_write32(ch_base + CDMA_CH_CSR, 0x021c'0009u);
}

static bool cdma_wait(uint32_t dma_ch)
{
    uintptr_t ch_base = CDMA_BASE + (uintptr_t)dma_ch * CDMA_CH_STRIDE;
    for (auto t = timer_timeout_start_us(NAND_TIMEOUT_US); !timer_timeout_expired(t);) {
        uint32_t csr = mmio_read32(ch_base + CDMA_CH_CSR);
        if (csr & 0x0004'0000u)
            return false;
        if (csr & 0x0008'0000u) {
            mmio_write32(ch_base + CDMA_CH_CSR, 0x0008'0000u);
            if (mmio_read32(ch_base + CDMA_CH_CNT) == 0u) {
                __asm__ volatile("dsb sy" ::: "memory");
                return true;
            }
        }
    }
    return false;
}

#define wait_us(cond)                                                                              \
    ({                                                                                             \
        bool _ok = false;                                                                          \
        for (auto _t = timer_timeout_start_us(NAND_TIMEOUT_US); !timer_timeout_expired(_t);) {     \
            if (cond) {                                                                            \
                _ok = true;                                                                        \
                break;                                                                             \
            }                                                                                      \
        }                                                                                          \
        _ok;                                                                                       \
    })

static bool mmio_wait_ack(uintptr_t reg, uint32_t mask)
{
    if (!wait_us((mmio_read32(reg) & mask) == mask))
        return false;
    mmio_write32(reg, mask);
    return true;
}

static bool fmi_wait_fifo(uintptr_t fmi)
{
    return wait_us(mmio_read32(fmi + FMI_REG_DEBUG0) & 0x18u);
}
static bool ecc_wait_results(uintptr_t ecc, uint32_t count)
{
    return wait_us((mmio_read32(ecc + ECC_REG_FIFO_PTR) & 0x3fu) >= count);
}

static void fmi_reset_ctrl(uintptr_t fmi, uint32_t if_ctrl)
{
    uintptr_t fmc = fmi + FMI_FMC_OFF;
    mmio_write32(fmi + FMI_REG_CONTROL, 6u);
    mmio_write32(fmc + FMC_REG_ON, 1u);
    mmio_write32(fmc + FMC_REG_IF_CTRL, if_ctrl);
    mmio_write32(fmc + FMC_REG_CE_CTRL, 0u);
    mmio_write32(fmc + FMC_REG_INT_MASK, 0u);
    mmio_write32(fmi + FMI_REG_INT_EN, 0u);
    mmio_write32(fmc + FMC_REG_STATUS, 0x0031'ffffu);
    mmio_write32(fmi + FMI_REG_INT_PEND, 0xffff'ffffu);
}

static bool nand_cmd1(uintptr_t fmc, uint8_t cmd)
{
    mmio_write32(fmc + FMC_REG_CMD, (uint32_t)cmd);
    mmio_write32(fmc + FMC_REG_RW_CTRL, 0x1u);
    return mmio_wait_ack(fmc + FMC_REG_STATUS, 0x1u);
}

static bool nand_wait_ready(uintptr_t fmi)
{
    uintptr_t fmc = fmi + FMI_FMC_OFF;
    mmio_write32(fmc + FMC_REG_IF_CTRL, mmio_read32(fmc + FMC_REG_IF_CTRL) & ~0x0010'0000u);
    mmio_write32(fmc + FMC_REG_RBB_CONFIG, 0x4040u);
    if (!nand_cmd1(fmc, 0x70u))
        return false;

    mmio_write32(fmc + FMC_REG_INT_MASK, 0u);
    mmio_write32(fmi + FMI_REG_INT_EN, 0u);
    mmio_write32(fmc + FMC_REG_STATUS, 0x0031'ffffu);
    mmio_write32(fmi + FMI_REG_INT_PEND, 0xfu);
    mmio_write32(fmc + FMC_REG_DATANUM, 0u);
    mmio_write32(fmc + FMC_REG_RW_CTRL, 0x50u);

    bool ready = mmio_wait_ack(fmc + FMC_REG_STATUS, 0x20u);
    mmio_write32(fmc + FMC_REG_RW_CTRL, 0u);
    return ready && nand_cmd1(fmc, 0x00u);
}

static bool fmi_start_read(uintptr_t fmi, uint32_t pin, uint32_t nand_page)
{
    uintptr_t fmc = fmi + FMI_FMC_OFF, ecc = fmi + FMI_ECC_OFF;
    fmi_reset_ctrl(fmi, NAND_IF_CTRL_NORMAL);
    mmio_write32(ecc + ECC_REG_RESULT, 1u);
    mmio_write32(ecc + ECC_REG_PND, 0x3ffu);
    mmio_write32(fmc + FMC_REG_CE_CTRL, 1u << pin);
    mmio_write32(fmc + FMC_REG_ADDR0, (nand_page & 0xffffu) << 16);
    mmio_write32(fmc + FMC_REG_ADDR1, (nand_page >> 16) & 0xffu);
    mmio_write32(fmc + FMC_REG_ADDRNUM, 4u);
    mmio_write32(fmc + FMC_REG_CMD, 0x3000u);
    mmio_write32(fmc + FMC_REG_RW_CTRL, 0xbu);
    return mmio_wait_ack(fmc + FMC_REG_STATUS, 0xbu) && nand_wait_ready(fmi);
}

static bool fmi_reset_ce(uint32_t bus, uint32_t pin)
{
    uintptr_t fmc = fmi_base(bus) + FMI_FMC_OFF;
    mmio_write32(fmc + FMC_REG_CE_CTRL, 1u << pin);
    defer mmio_write32(fmc + FMC_REG_CE_CTRL, 0u);
    return nand_cmd1(fmc, 0xffu);
}

static bool fmi_read_id(uint32_t bus, uint32_t pin, uint8_t id_out[8])
{
    uintptr_t fmi = fmi_base(bus), fmc = fmi + FMI_FMC_OFF;
    defer fmi_reset_ctrl(fmi, 0xf0ffu);

    mmio_write32(fmc + FMC_REG_CE_CTRL, 1u << pin);
    mmio_write32(fmc + FMC_REG_CMD, 0x90u);
    mmio_write32(fmc + FMC_REG_ADDR0, 0u);
    mmio_write32(fmc + FMC_REG_ADDRNUM, 0u);
    mmio_write32(fmc + FMC_REG_RW_CTRL, 0x9u);
    if (!mmio_wait_ack(fmc + FMC_REG_STATUS, 0x9u))
        return false;

    mmio_write32(fmi + FMI_REG_CONFIG, 0u);
    mmio_write32(fmi + FMI_REG_DATA_SIZE, 0x801u);
    mmio_write32(fmi + FMI_REG_INT_PEND, 0xfu);
    mmio_write32(fmi + FMI_REG_CONTROL, 3u);
    if (!mmio_wait_ack(fmi + FMI_REG_INT_PEND, 2u) || !fmi_wait_fifo(fmi))
        return false;

    wr32(id_out + 0u, mmio_read32(fmi + FMI_REG_DATA_BUF));
    wr32(id_out + 4u, mmio_read32(fmi + FMI_REG_DATA_BUF));
    return true;
}

static bool fmi_read_bootpage_pio(uint32_t ce, uint32_t nand_page, uint8_t *out_1536)
{
    uint32_t bus = 0u, pin = 0u;
    fmi_ce_map(ce, &bus, &pin);
    uintptr_t fmi = fmi_base(bus), ecc = fmi + FMI_ECC_OFF;
    defer fmi_reset_ctrl(fmi, NAND_IF_CTRL_NORMAL);

    if (!fmi_start_read(fmi, pin, nand_page))
        return false;

    mmio_write32(ecc + ECC_REG_CON1, NAND_ECC_CON1_BOOT);
    mmio_write32(fmi + FMI_REG_CONFIG, NAND_FMI_CFG_BOOTPAGE);
    mmio_write32(fmi + FMI_REG_DATA_SIZE, NAND_FMI_SIZE_BOOT);

    for (uint32_t sec = 0u; sec < 3u; sec++) {
        mmio_write32(fmi + FMI_REG_INT_PEND, 0xffff'ffffu);
        mmio_write32(fmi + FMI_REG_CONTROL, 3u);
        if (!mmio_wait_ack(fmi + FMI_REG_INT_PEND, 2u) || !fmi_wait_fifo(fmi))
            return false;
        uint8_t *dst = out_1536 + sec * 512u;
        for (uint32_t w = 0u; w < 128u; w++)
            wr32(dst + w * 4u, mmio_read32(fmi + FMI_REG_DATA_BUF));
    }

    bool ok = ecc_wait_results(ecc, 3u);
    if (ok) {
        for (uint32_t sec = 0u; sec < 3u; sec++)
            if (mmio_read32(ecc + ECC_REG_RESULT) & 0x07u)
                ok = false;
    }
    return ok;
}

static uint32_t fmi_read_sectors_raw(uint32_t ce,
                                     uint32_t nand_page,
                                     uint32_t sectors,
                                     uint8_t *data_out,
                                     uint8_t *meta_out)
{
    uint32_t bus = 0u, pin = 0u;
    fmi_ce_map(ce, &bus, &pin);
    uintptr_t fmi = fmi_base(bus), fmc = fmi + FMI_FMC_OFF, ecc = fmi + FMI_ECC_OFF;
    defer fmi_reset_ctrl(fmi, NAND_IF_CTRL_NORMAL);

    if (!fmi_start_read(fmi, pin, nand_page))
        return FMI_READ_ERR;

    mmio_write32(fmc + FMC_REG_STATUS, 0x0031'ffffu);
    mmio_write32(fmi + FMI_REG_INT_PEND, 0xffff'ffffu);
    mmio_write32(fmi + FMI_REG_CONFIG, NAND_FMI_CFG_NORMAL);
    mmio_write32(fmi + FMI_REG_DATA_SIZE, (NAND_FMI_SIZE_NORMAL & ~0xffu) | sectors);
    mmio_write32(ecc + ECC_REG_CON1, NAND_ECC_CON1_NORMAL);
    mmio_write32(fmi + FMI_REG_CONTROL, 3u);

    uint32_t data_bytes = sectors * 1024u;
    cdma_prep_rx(bus, true, data_out, data_bytes);
    cdma_prep_rx(bus, false, meta_out, NAND_VALID_META_BYTES);
    __asm__ volatile("dsb sy" ::: "memory");
    timer_delay_us(1u);
    cdma_kick_rx(fmi, bus, true, data_bytes);
    cdma_kick_rx(fmi, bus, false, NAND_VALID_META_BYTES);

    uint32_t dma_d = 5u + bus * 2u, dma_m = dma_d + 1u;
    bool ok_d = cdma_wait(dma_d), ok_m = cdma_wait(dma_m);
    bool ok_fmi = mmio_wait_ack(fmi + FMI_REG_INT_PEND, 2u);
    bool ok_ecc = ecc_wait_results(ecc, sectors);

    uint32_t blank_cnt = 0u, uecc_cnt = 0u;
    if (ok_ecc) {
        for (uint32_t s = 0u; s < sectors; s++) {
            uint32_t r = mmio_read32(ecc + ECC_REG_RESULT);
            if ((r & 2u) && ((r >> 8) & 0x3fu) <= 2u)
                blank_cnt++;
            else if (r & 7u)
                uecc_cnt++;
        }
    }

    if (!ok_d || !ok_m || !ok_fmi || !ok_ecc) {
        mmio_write32(CDMA_BASE + (uintptr_t)dma_d * CDMA_CH_STRIDE + CDMA_CH_CSR, 2u);
        mmio_write32(CDMA_BASE + (uintptr_t)dma_m * CDMA_CH_STRIDE + CDMA_CH_CSR, 2u);
        return FMI_READ_ERR;
    }
    if (blank_cnt == sectors)
        return FMI_READ_BLANK;
    if (uecc_cnt != 0u || blank_cnt != 0u)
        return FMI_READ_ERR;

    mmu_dcache_invalidate_range(data_out, (sectors * 1024u + 63u) & ~63u);
    mmu_dcache_invalidate_range(meta_out, 64u);

    for (uint32_t k = 0u; k < 3u; k++)
        wr32(meta_out + k * 4u, le32(meta_out + k * 4u) ^ g_whiten_tbl[(nand_page + k) & 0xffu]);
    meta_out[10] = 0xffu;
    meta_out[11] = 0xffu;
    return FMI_READ_OK;
}

static uint32_t fmi_read_sectors_whiten(uint32_t ce,
                                        uint32_t nand_page,
                                        uint32_t sectors,
                                        page_buf_t *data_out,
                                        uint8_t *meta_out)
{
    uint32_t st = fmi_read_sectors_raw(ce, nand_page, sectors, data_out->b, meta_out);
    if (st == FMI_READ_OK)
        decrypt_data_words(
            data_out->w, (sectors * 1024u) / 4u, nand_page, 0u, DATA_AES_WHT_CBC_PPN);
    return st;
}

static bool h2fmi_hw_init()
{
    g_nand_readid = 0u;

    pmgr_ps_enable(PMGR_PS_CDMA);
    pmgr_ps_enable(PMGR_PS_FMI0);
    pmgr_ps_enable(PMGR_PS_FMI0_BCH);
    pmgr_ps_enable(PMGR_PS_FMI1);
    pmgr_ps_enable(PMGR_PS_FMI1_BCH);
    pmgr_clk_ensure_enabled(PMGR_CLK_CDMA);
    pmgr_clk_ensure_enabled(PMGR_CLK_FMI);
    pmgr_ps_reset(PMGR_PS_FMI0, 10u);
    pmgr_ps_reset(PMGR_PS_FMI1, 10u);

    whiten_meta_init();
    aes_init();

    for (uint32_t bus = 0u; bus < NAND_NUM_BUSES; bus++) {
        uintptr_t fmi = fmi_base(bus);
        fmi_reset_ctrl(fmi, 0xf0ffu);
        mmio_write32(fmi + FMI_ECC_OFF + ECC_REG_MASK, 0u);
        for (uint32_t pin = 0u; pin < NAND_CES_PER_BUS; pin++)
            fmi_reset_ce(bus, pin);
    }
    timer_delay_us(50'000u);

    uint32_t found = 0u;
    for (uint32_t bus = 0u; bus < NAND_NUM_BUSES; bus++) {
        for (uint32_t pin = 0u; pin < NAND_CES_PER_BUS; pin++) {
            uint8_t id[8] = {};
            if (fmi_read_id(bus, pin, id) && id[0] != 0x00u && id[0] != 0xffu) {
                if (found++ == 0u)
                    g_nand_readid = le32(id);
            }
        }
        mmio_write32(fmi_base(bus) + FMI_FMC_OFF + FMC_REG_IF_CTRL, NAND_IF_CTRL_NORMAL);
    }
    return found == NAND_NUM_CES;
}

// fpart
static uint16_t fpart_ptab_count(uint32_t off, uint32_t tag, uint32_t body_len)
{
    const uint8_t *p = g_ptab + off;
    if (le32(p) != tag || fletcher16(p, body_len) != le16(p + body_len))
        return 0u;
    uint16_t cnt = le16(p + 4u);
    return (cnt <= 64u) ? cnt : 0u;
}

static bool fpart_init()
{
    bool got = false;
    for (uint32_t ce = 0u; ce < NAND_NUM_CES && !got; ce++) {
        for (uint32_t pg = 0u; pg < 2u; pg++) {
            if (fmi_read_bootpage_pio(ce, pg, g_ptab) && !memcmp(g_ptab, "ndrG", 4u) &&
                le32(g_ptab + 8u) < 2u) {
                got = true;
                break;
            }
        }
    }
    if (!got)
        return false;

    g_has_cemetery = (le32(g_ptab + 12u) >= 6u) && (le32(g_ptab + 0x220u) & 1u) &&
                     (le32(g_ptab + 0x224u) == 0xdead'cafeu);
    g_ptab_spare_cnt = fpart_ptab_count(0x250u, 0x7370'4172u, 0x10au);
    g_ptab_subst_cnt = fpart_ptab_count(0x35cu, 0x7375'6273u, 0x4au);

    for (uint32_t i = 0u; i < 32u; i++) {
        const uint8_t *ent = g_ptab + 0x400u + i * 16u;
        uint32_t tag = le32(ent);
        if (tag == 0x6673'7973u || tag == 0x7379'7366u) {
            uint32_t p_off = le32(ent + 4u), p_flg = le32(ent + 12u);
            uint32_t width = (p_flg & 8u) ? p_off : NAND_NUM_CES;
            uint32_t blk_off = (p_flg & 2u) ? p_off : 0u;
            if (width == 0u || width > NAND_NUM_CES || blk_off >= NAND_BLOCKS_PER_CE)
                return false;
            g_fsys_width = width;
            g_fsys_blk_off = blk_off;
            g_fsys_blk_depth = le32(ent + 8u);
            return true;
        }
    }
    return false;
}

static void fpart_map_phys_block(uint32_t ce,
                                 uint32_t phys_blk,
                                 uint32_t *out_ce,
                                 uint32_t *out_phys_blk)
{
    if (g_has_cemetery && g_ptab_subst_cnt > 0u) {
        uint64_t lin64 = (uint64_t)phys_blk * g_fsys_width + ce;
        if (lin64 < 32ull * 8ull) {
            uint32_t lin = (uint32_t)lin64;
            uint32_t byte_idx = lin >> 3, bit_mask = 1u << (lin & 7u);
            if ((g_ptab[0x22eu + byte_idx] & bit_mask) != 0u) {
                uint32_t bit_rank = (uint32_t)__builtin_popcount(
                    (uint32_t)g_ptab[0x22eu + byte_idx] & (bit_mask - 1u));
                for (uint32_t b = 0u; b < byte_idx; b++)
                    bit_rank += (uint32_t)__builtin_popcount((uint32_t)g_ptab[0x22eu + b]);
                if (bit_rank < g_ptab_subst_cnt) {
                    uint8_t sp_idx = g_ptab[0x366u + bit_rank];
                    if (sp_idx < g_ptab_spare_cnt) {
                        uint32_t e = le32(g_ptab + 0x25au + (uint32_t)sp_idx * 4u);
                        uint32_t s_ce = e >> 24;
                        uint32_t s_blk = e & 0x00ff'ffffu;
                        if (s_ce < NAND_NUM_CES && s_blk < NAND_BLOCKS_PER_CE) {
                            *out_ce = s_ce;
                            *out_phys_blk = s_blk;
                            return;
                        }
                    }
                }
            }
        }
    }
    *out_ce = ce;
    *out_phys_blk = phys_blk;
}

// vsvfl
static bool vfl_cxt_valid(const uint32_t *words)
{
    uint32_t sum = 0xaabb'ccddu, xsum = 0xaabb'ccddu;
    for (uint32_t i = 0u; i < 0x1feu; i++) {
        sum += words[i];
        xsum ^= words[i];
    }
    return sum == words[0x1feu] && xsum == words[0x1ffu];
}

static uint32_t vfl_read_cxt(uint32_t ce, uint32_t blk, uint32_t pg, bool require_cxt_meta)
{
    uint32_t pce = 0u, pblk = 0u;
    fpart_map_phys_block(ce, blk, &pce, &pblk);
    uint32_t nand_page = pblk * NAND_PAGES_PER_BLOCK + pg;
    uint32_t st = fmi_read_sectors_raw(pce, nand_page, 2u, g_dma->scratch[0].b, g_dma->meta);
    if (st != FMI_READ_OK)
        return st;
    if (require_cxt_meta && (g_dma->meta[8] != 0x00u || g_dma->meta[9] != 0x80u))
        return FMI_READ_ERR;
    decrypt_data_words(g_dma->scratch[0].w, (2u * 1024u) / 4u, nand_page, 0u, DATA_AES_WHT_CBC_PPN);
    return !vfl_cxt_valid(g_dma->scratch[0].w) ? FMI_READ_ERR : FMI_READ_OK;
}

static bool vsvfl_try_open()
{
    uint32_t best_age = 0xffff'ffffu, best_ce = 0u;

    for (uint32_t ce = 0u; ce < NAND_NUM_CES; ce++) {
        uint16_t cxt_blks[4] = {};
        bool found_any = false;

        uint32_t scan_end = g_fsys_blk_off + 200u;
        if (scan_end < g_fsys_blk_off || scan_end > NAND_BLOCKS_PER_CE)
            scan_end = NAND_BLOCKS_PER_CE;
        for (uint32_t blk = g_fsys_blk_off; blk < scan_end && !found_any; blk++) {
            for (uint32_t pg = 0u; pg < 8u; pg++) {
                uint32_t st = vfl_read_cxt(ce, blk, pg, true);
                if (st == FMI_READ_OK) {
                    for (uint32_t k = 0u; k < countof(cxt_blks); k++)
                        cxt_blks[k] = le16(g_dma->scratch[0].b + 0x68eu + k * 2u);
                    found_any = true;
                    break;
                }
                if (st == FMI_READ_BLANK)
                    break;
            }
        }
        if (!found_any)
            return false;

        uint32_t min_blk_age = 0xffff'ffffu;
        uint16_t win_blk = 0xffffu;
        for (uint32_t k = 0u; k < countof(cxt_blks); k++) {
            uint16_t b = cxt_blks[k];
            if (b < NAND_BLOCKS_PER_CE && vfl_read_cxt(ce, b, 0u, false) == FMI_READ_OK) {
                uint32_t age = g_dma->scratch[0].w[0];
                if (age != 0u && age <= min_blk_age) {
                    min_blk_age = age;
                    win_blk = b;
                }
            }
        }
        if (win_blk == 0xffffu)
            return false;

        bool got_cxt = false;
        for (uint32_t pg = 0u; pg < NAND_PAGES_PER_BLOCK; pg += 8u) {
            if (vfl_read_cxt(ce, win_blk, pg, false) != FMI_READ_OK)
                break;
            memcpy(g_vfl_cxt[ce], g_dma->scratch[0].b, 2048u);
            got_cxt = true;
        }
        if (!got_cxt)
            return false;

        uint32_t ce_age = le32(g_vfl_cxt[ce]);
        if (ce_age != 0u && ce_age <= best_age) {
            best_age = ce_age;
            best_ce = ce;
        }
    }

    g_vfl_data_vbs = le16(g_vfl_cxt[best_ce] + 0x696u);
    g_vfl_good_blks_per_plane = le16(g_vfl_cxt[best_ce] + 0x698u);
    return g_vfl_data_vbs > 0u;
}

static void vsvfl_build_remap_table()
{
    uint32_t avail_per_plane = NAND_BLOCKS_PER_CE / NAND_BANKS_PER_CE;
    uint32_t spare_per_plane = (avail_per_plane > g_vfl_good_blks_per_plane)
                                   ? (avail_per_plane - g_vfl_good_blks_per_plane)
                                   : 0u;
    uint32_t num_spares = spare_per_plane * NAND_BANKS_PER_CE;
    if (num_spares > 800u)
        num_spares = 800u;

    for (uint32_t ce = 0u; ce < NAND_NUM_CES; ce++) {
        uint16_t *map = g_vfl_remap[ce];
        for (uint32_t blk = 0u; blk < NAND_BLOCKS_PER_CE; blk++)
            map[blk] = (uint16_t)blk;
        if (spare_per_plane == 0u)
            continue;
        const uint8_t *tbl = g_vfl_cxt[ce] + 0x26u;
        for (uint32_t i = 0u; i < num_spares; i++) {
            uint16_t bad = le16(tbl + i * 2u);
            if (bad < NAND_BLOCKS_PER_CE && map[bad] == bad) {
                uint32_t bank = i / spare_per_plane;
                uint32_t off = i % spare_per_plane;
                map[bad] = (uint16_t)(((g_vfl_good_blks_per_plane + off) << 1) | bank);
            }
        }
    }
}

static bool vsvfl_init()
{
    g_ce_split_mode = false;
    bool ok = vsvfl_try_open();
    if (!ok) {
        g_ce_split_mode = true;
        ok = vsvfl_try_open();
    }
    if (ok)
        vsvfl_build_remap_table();
    return ok;
}

static inline uint32_t vsvfl_remap_block(uint32_t ce, uint32_t t_blk)
{
    return (t_blk < NAND_BLOCKS_PER_CE) ? (uint32_t)g_vfl_remap[ce][t_blk] : t_blk;
}

static bool vsvfl_vpn_to_nand(uint32_t vpn, uint32_t *out_ce, uint32_t *out_nand_page)
{
    uint32_t vblk = vpn / VFL_PAGES_PER_VB;
    if (g_vfl_data_vbs == 0u || vblk >= g_vfl_data_vbs)
        return false;
    uint32_t bank = vpn % NAND_NUM_BANKS;
    uint32_t ce = bank % NAND_NUM_CES, plane = bank / NAND_NUM_CES;

    uint32_t phys_blk = vsvfl_remap_block(ce, (vblk << 1) | plane);
    uint32_t pce = 0u, pblk = 0u;
    fpart_map_phys_block(ce, phys_blk, &pce, &pblk);
    if (pce >= NAND_NUM_CES || pblk >= NAND_BLOCKS_PER_CE)
        return false;

    uint32_t nand_page = pblk * NAND_PAGES_PER_BLOCK + ((vpn % VFL_PAGES_PER_VB) / NAND_NUM_BANKS);
    if (nand_page >= (1u << 24))
        return false;
    *out_ce = pce;
    *out_nand_page = nand_page;
    return true;
}

static uint32_t vsvfl_read_meta(uint32_t vpn)
{
    uint32_t ce = 0u, nand_page = 0u;
    if (!vsvfl_vpn_to_nand(vpn, &ce, &nand_page))
        return FMI_READ_ERR;
    return fmi_read_sectors_raw(ce, nand_page, 1u, g_dma->scratch[0].b, g_dma->meta);
}

static uint32_t vsvfl_read_whiten_page(uint32_t vpn, page_buf_t *data)
{
    uint32_t ce = 0u, nand_page = 0u;
    if (!vsvfl_vpn_to_nand(vpn, &ce, &nand_page))
        return FMI_READ_ERR;
    return fmi_read_sectors_whiten(ce, nand_page, 8u, data, g_dma->meta);
}

// yaftl
static void sort_vbs_asc(vb_scan_t *arr, uint32_t count)
{
    for (uint32_t i = 1u; i < count; i++) {
        vb_scan_t key = arr[i];
        uint32_t j = i;
        while (j > 0u && arr[j - 1u].age > key.age) {
            arr[j] = arr[j - 1u];
            j--;
        }
        arr[j] = key;
    }
}

static uint32_t yaftl_ov_find(uint32_t lpn)
{
    uint32_t slot = (lpn * 2654435761u) & (YAFTL_OV_CAP - 1u);
    for (uint32_t step = 0u; step < YAFTL_OV_CAP; step++) {
        if (g_ov_lpn[slot] == lpn || g_ov_lpn[slot] == 0xffff'ffffu)
            return slot;
        slot = (slot + 1u) & (YAFTL_OV_CAP - 1u);
    }
    return YAFTL_OV_CAP;
}

static void yaftl_ov_put(uint32_t lpn, uint32_t vpn, uint32_t age)
{
    uint32_t s = yaftl_ov_find(lpn);
    if (s >= YAFTL_OV_CAP) {
        g_ov_overflow = true;
        return;
    }
    if (g_ov_lpn[s] == 0xffff'ffffu) {
        if (g_ov_cnt >= (YAFTL_OV_CAP * 3u) / 4u) {
            g_ov_overflow = true;
            return;
        }
        g_ov_lpn[s] = lpn;
        g_ov_cnt++;
    } else if (age < g_ov_age[s]) {
        return;
    }
    g_ov_vpn[s] = vpn;
    g_ov_age[s] = age;
}

static void yaftl_toc_update(uint32_t idx_no, uint32_t vpn, uint32_t age)
{
    if (idx_no < MAX_INDEX_PAGES && age >= g_toc_age[idx_no]) {
        if (g_toc_vpn[idx_no] == 0xffff'ffffu)
            g_yaftl_found_idx_pages++;
        g_toc_vpn[idx_no] = vpn;
        g_toc_age[idx_no] = age;
    }
}

static bool yaftl_read_btoc(uint32_t btoc_vpn, uint32_t *out_age)
{
    if (vsvfl_read_whiten_page(btoc_vpn, &g_dma->scratch[0]) != FMI_READ_OK ||
        vsvfl_read_whiten_page(btoc_vpn + 1u, &g_dma->scratch[1]) != FMI_READ_OK ||
        (g_dma->meta[9] & 0x08u) == 0u) {
        return false;
    }
    *out_age = le32(g_dma->meta + 4u);
    return true;
}

static bool yaftl_open()
{
    uint32_t total_vbs = (g_vfl_data_vbs > MAX_VBS) ? MAX_VBS : g_vfl_data_vbs;
    uint32_t data_pages_per_vb = VFL_PAGES_PER_VB - 2u;

    g_yaftl_max_lpn = total_vbs * data_pages_per_vb;

    memset_explicit(g_toc_vpn, 0xff, (uint32_t)sizeof(g_toc_vpn));
    memset_explicit(g_toc_age, 0, (uint32_t)sizeof(g_toc_age));
    memset_explicit(g_ov_lpn, 0xff, (uint32_t)sizeof(g_ov_lpn));
    memset_explicit(g_idx_cache_no, 0xff, (uint32_t)sizeof(g_idx_cache_no));
    memset_explicit(g_idx_cache_lru, 0, (uint32_t)sizeof(g_idx_cache_lru));
    memset_explicit(g_lpn_cache_lpn, 0xff, (uint32_t)sizeof(g_lpn_cache_lpn));
    memset_explicit(g_lpn_cache_lru, 0, (uint32_t)sizeof(g_lpn_cache_lru));

    g_ov_cnt = g_idx_lru_clock = g_lpn_lru_clock = 0u;
    g_ov_overflow = false;
    g_yaftl_found_idx_pages = g_yaftl_open_vbs = 0u;
    g_data_aes_mode = -1;

    vb_scan_t idx_vbs[64];
    uint32_t idx_cnt = 0u, data_cnt = 0u;

    for (uint32_t vb = 0u; vb < total_vbs; vb++) {
        if (vsvfl_read_meta(vb * VFL_PAGES_PER_VB) != FMI_READ_OK)
            continue;
        uint8_t flags = g_dma->meta[9];
        if (flags & 0x04u) {
            uint32_t age = le32(g_dma->meta + 4u);
            if (idx_cnt < countof(idx_vbs)) {
                idx_vbs[idx_cnt++] = (vb_scan_t){.vb = vb, .age = age};
            } else {
                uint32_t m = 0u;
                for (uint32_t k = 1u; k < countof(idx_vbs); k++)
                    if (idx_vbs[k].age < idx_vbs[m].age)
                        m = k;
                if (age > idx_vbs[m].age)
                    idx_vbs[m] = (vb_scan_t){.vb = vb, .age = age};
            }
        } else if ((flags & 0x10u) && data_cnt < countof(g_data_vb_list)) {
            g_data_vb_list[data_cnt++] = (uint16_t)vb;
        }
    }

    sort_vbs_asc(idx_vbs, idx_cnt);

    for (uint32_t i = 0u; i < idx_cnt; i++) {
        uint32_t base_vpn = idx_vbs[i].vb * VFL_PAGES_PER_VB;
        uint32_t btoc_vpn = base_vpn + data_pages_per_vb, bage = 0u;
        uint32_t ce1 = 0u, np1 = 0u;
        bool got_btoc = false;
        if (vsvfl_vpn_to_nand(btoc_vpn + 1u, &ce1, &np1) &&
            fmi_read_sectors_raw(ce1, np1, 8u, g_dma->scratch[1].b, g_dma->meta) == FMI_READ_OK &&
            (g_dma->meta[9] & 0x08u)) {
            bage = le32(g_dma->meta + 4u);
            decrypt_data_words(g_dma->scratch[1].w, NAND_PAGE_WORDS, np1, 0u, DATA_AES_WHT_CBC_PPN);
            got_btoc = (vsvfl_read_whiten_page(btoc_vpn, &g_dma->scratch[0]) == FMI_READ_OK);
        }
        if (got_btoc) {
            for (uint32_t p = 0u; p < data_pages_per_vb; p++)
                yaftl_toc_update(g_dma->scratch[p / 2048u].w[p % 2048u], base_vpn + p, bage);
        } else {
            for (uint32_t p = 0u; p < data_pages_per_vb; p++) {
                uint32_t st = vsvfl_read_meta(base_vpn + p);
                if (st == FMI_READ_BLANK)
                    break;
                if (st == FMI_READ_OK && (g_dma->meta[9] & 0x04u))
                    yaftl_toc_update(le32(g_dma->meta), base_vpn + p, le32(g_dma->meta + 4u));
            }
        }
    }

    vb_scan_t top_closed[16];
    uint32_t top_closed_cnt = 0u;

    for (uint32_t i = 0u; i < data_cnt; i++) {
        uint32_t vb = g_data_vb_list[i];
        uint32_t base_vpn = vb * VFL_PAGES_PER_VB;
        uint32_t st = vsvfl_read_meta(base_vpn + data_pages_per_vb + 1u);
        if (st == FMI_READ_BLANK) {
            g_yaftl_open_vbs++;
            for (uint32_t p = 0u; p < data_pages_per_vb; p++) {
                uint32_t pst = vsvfl_read_meta(base_vpn + p);
                if (pst == FMI_READ_BLANK)
                    break;
                if (pst == FMI_READ_OK && (g_dma->meta[9] & 0x10u)) {
                    uint32_t lpn = le32(g_dma->meta);
                    if (lpn < g_yaftl_max_lpn)
                        yaftl_ov_put(lpn, base_vpn + p, le32(g_dma->meta + 4u));
                }
            }
        } else if (st == FMI_READ_OK && (g_dma->meta[9] & 0x08u)) {
            uint32_t age = le32(g_dma->meta + 4u);
            if (top_closed_cnt < countof(top_closed)) {
                top_closed[top_closed_cnt++] = (vb_scan_t){.vb = vb, .age = age};
            } else {
                uint32_t m = 0u;
                for (uint32_t k = 1u; k < countof(top_closed); k++)
                    if (top_closed[k].age < top_closed[m].age)
                        m = k;
                if (age > top_closed[m].age)
                    top_closed[m] = (vb_scan_t){.vb = vb, .age = age};
            }
        }
    }

    sort_vbs_asc(top_closed, top_closed_cnt);
    for (uint32_t i = top_closed_cnt; i-- > 0u;) {
        uint32_t base_vpn = top_closed[i].vb * VFL_PAGES_PER_VB, bage = 0u;
        if (yaftl_read_btoc(base_vpn + data_pages_per_vb, &bage)) {
            for (uint32_t p = 0u; p < data_pages_per_vb; p++) {
                uint32_t lpn = g_dma->scratch[p / 2048u].w[p % 2048u];
                if (lpn < g_yaftl_max_lpn)
                    yaftl_ov_put(lpn, base_vpn + p, bage);
            }
        }
    }

    if (g_ov_overflow)
        return false;
    return g_yaftl_found_idx_pages > 0u || g_ov_cnt > 0u;
}

static uint32_t lru_find_or_evict(uint32_t key,
                                  const uint32_t *keys,
                                  const uint32_t *lrus,
                                  uint32_t n,
                                  bool *hit)
{
    uint32_t lru_slot = 0u;
    for (uint32_t i = 0u; i < n; i++) {
        if (keys[i] == key) {
            *hit = true;
            return i;
        }
        if (lrus[i] < lrus[lru_slot])
            lru_slot = i;
    }
    *hit = false;
    return lru_slot;
}

static bool yaftl_get_idx_page(uint32_t idx_no, const page_buf_t **out_buf, uint32_t *out_iage)
{
    bool hit = false;
    uint32_t slot =
        lru_find_or_evict(idx_no, g_idx_cache_no, g_idx_cache_lru, IDX_CACHE_SLOTS, &hit);
    if (!hit) {
        g_idx_cache_no[slot] = 0xffff'ffffu;
        if (vsvfl_read_whiten_page(g_toc_vpn[idx_no], &g_dma->idx_cache[slot]) != FMI_READ_OK)
            return false;
        g_idx_cache_no[slot] = idx_no;
        g_idx_cache_age[slot] = le32(g_dma->meta + 4u);
    }
    g_idx_cache_lru[slot] = ++g_idx_lru_clock;
    *out_buf = &g_dma->idx_cache[slot];
    *out_iage = g_idx_cache_age[slot];
    return true;
}

static bool yaftl_resolve_lpn(uint32_t lpn, uint32_t *out_vpn)
{
    if (lpn >= g_yaftl_max_lpn)
        return false;

    uint32_t ovs = yaftl_ov_find(lpn);
    bool has_ov = (ovs < YAFTL_OV_CAP && g_ov_lpn[ovs] == lpn);

    uint32_t idx_no = lpn / 2048u;
    if (idx_no >= MAX_INDEX_PAGES)
        return false;

    uint32_t vpn = 0xffff'ffffu;
    if (g_toc_vpn[idx_no] == 0xffff'ffffu) {
        if (has_ov)
            vpn = g_ov_vpn[ovs];
    } else {
        const page_buf_t *idx_buf = nullptr;
        uint32_t iage = 0u;
        if (!yaftl_get_idx_page(idx_no, &idx_buf, &iage))
            return false;
        vpn = (has_ov && g_ov_age[ovs] >= iage) ? g_ov_vpn[ovs] : idx_buf->w[lpn % 2048u];
    }
    *out_vpn = vpn;
    return true;
}

static const page_buf_t *yaftl_read_lpn_cached(uint32_t lpn)
{
    uint32_t vpn = 0xffff'ffffu;
    if (!yaftl_resolve_lpn(lpn, &vpn))
        return nullptr;
    if (vpn == 0xffff'ffffu)
        return &g_zero_page;

    bool hit = false;
    uint32_t slot = lru_find_or_evict(lpn, g_lpn_cache_lpn, g_lpn_cache_lru, LPN_CACHE_SLOTS, &hit);
    if (hit) {
        g_lpn_cache_lru[slot] = ++g_lpn_lru_clock;
        return &g_dma->lpn_cache[slot];
    }

    uint32_t ce = 0u, nand_page = 0u;
    if (!vsvfl_vpn_to_nand(vpn, &ce, &nand_page))
        return nullptr;
    page_buf_t *dst = &g_dma->lpn_cache[slot];
    g_lpn_cache_lpn[slot] = 0xffff'ffffu;
    if (fmi_read_sectors_raw(ce, nand_page, 8u, dst->b, g_dma->meta) != FMI_READ_OK)
        return nullptr;

    if (g_data_aes_mode < 0) {
        g_data_aes_mode = (int32_t)DATA_AES_DEF_CBC_LBA;
        for (uint32_t m = 0u; m < DATA_AES_COUNT; m++) {
            uint32_t probe[4] = {dst->w[0], dst->w[1], dst->w[2], dst->w[3]};
            decrypt_data_words(probe, 4u, nand_page, lpn, (data_aes_mode_t)m);
            if (!memcmp(probe, LWVM_V2_UUID, 16u)) {
                g_data_aes_mode = (int32_t)m;
                break;
            }
        }
    }

    decrypt_data_words(dst->w, NAND_PAGE_WORDS, nand_page, lpn, (data_aes_mode_t)g_data_aes_mode);
    g_lpn_cache_lpn[slot] = lpn;
    g_lpn_cache_lru[slot] = ++g_lpn_lru_clock;
    return dst;
}

static bool yaftl_read_lpn_direct(uint32_t lpn, uint8_t *out)
{
    for (uint32_t i = 0u; i < LPN_CACHE_SLOTS; i++) {
        if (g_lpn_cache_lpn[i] == lpn) {
            g_lpn_cache_lru[i] = ++g_lpn_lru_clock;
            memcpy(out, g_dma->lpn_cache[i].b, NAND_PAGE_BYTES);
            return true;
        }
    }

    uint32_t vpn = 0xffff'ffffu;
    if (!yaftl_resolve_lpn(lpn, &vpn))
        return false;
    if (vpn == 0xffff'ffffu) {
        memset_explicit(out, 0, NAND_PAGE_BYTES);
        return true;
    }

    if (g_data_aes_mode < 0)
        return false;
    uint32_t ce = 0u, nand_page = 0u;
    if (!vsvfl_vpn_to_nand(vpn, &ce, &nand_page))
        return false;
    if (fmi_read_sectors_raw(ce, nand_page, 8u, out, g_dma->meta) != FMI_READ_OK)
        return false;
    decrypt_data_words(
        (uint32_t *)(void *)out, NAND_PAGE_WORDS, nand_page, lpn, (data_aes_mode_t)g_data_aes_mode);
    return true;
}

// lwvm
static bool lwvm_open()
{
    static constexpr uint8_t HFS_UUID[16] = {
        0x48u,
        0x46u,
        0x53u,
        0x00u,
        0x00u,
        0x00u,
        0x11u,
        0xaau,
        0xaau,
        0x11u,
        0x00u,
        0x30u,
        0x65u,
        0x43u,
        0xecu,
        0xacu,
    };

    const page_buf_t *pg0 = yaftl_read_lpn_cached(0u);
    if (pg0 == nullptr || memcmp(pg0->b, LWVM_V2_UUID, 16u))
        return false;

    const uint8_t *hdr = pg0->b;
    uint64_t media_size = le64(hdr + 0x20u);
    uint32_t num_parts = le32(hdr + 0x28u);
    if (media_size < NAND_PAGE_BYTES || num_parts == 0u || num_parts > 8u)
        return false;

    uint64_t tmp = (media_size - 1ull) >> 10;
    g_lwvm_chunk_bits = tmp ? (64u - (uint32_t)__builtin_clzll(tmp)) : 0u;
    if (g_lwvm_chunk_bits < 13u || g_lwvm_chunk_bits > 32u)
        return false;

    uint32_t target_part = 0xffff'ffffu;
    for (uint32_t i = 0u; i < num_parts; i++) {
        const uint8_t *pe = hdr + 0x200u + i * 0x80u;
        if (!memcmp(pe, HFS_UUID, 16u) && (pe[0x36] & 1u) == 0u) {
            uint64_t p_start = le64(pe + 0x20u);
            uint64_t p_end = le64(pe + 0x28u);
            if (p_end < p_start || p_end >= media_size ||
                (p_end - p_start) == 0xffff'ffff'ffff'ffffull)
                return false;
            g_lwvm_part_size = p_end - p_start + 1ull;
            target_part = i;
            break;
        }
    }
    if (target_part == 0xffff'ffffu)
        return false;

    memset_explicit(g_lwvm_part_chunks, 0xff, (uint32_t)sizeof(g_lwvm_part_chunks));
    uint32_t max_lchunk = 0u;
    for (uint32_t pchunk = 0u; pchunk < countof(g_lwvm_part_chunks); pchunk++) {
        uint16_t entry = le16(hdr + 0x800u + pchunk * 2u);
        if ((uint32_t)(entry >> 12) == target_part) {
            uint32_t lchunk = entry & 0x3ffu;
            g_lwvm_part_chunks[lchunk] = (uint16_t)pchunk;
            if (lchunk + 1u > max_lchunk)
                max_lchunk = lchunk + 1u;
        }
    }
    g_lwvm_num_part_chunks = max_lchunk;
    return true;
}

static bool lwvm_read_part(uint64_t off, uint32_t len, void *dst)
{
    if (off > g_lwvm_part_size || len > g_lwvm_part_size - off)
        return false;
    uint8_t *out = (uint8_t *)dst;
    uint64_t chunk_mask = (1ull << g_lwvm_chunk_bits) - 1ull;

    while (len > 0u) {
        uint32_t lchunk = (uint32_t)(off >> g_lwvm_chunk_bits);
        if (lchunk >= g_lwvm_num_part_chunks || g_lwvm_part_chunks[lchunk] == 0xffffu)
            return false;

        uint64_t phys_off =
            ((uint64_t)g_lwvm_part_chunks[lchunk] << g_lwvm_chunk_bits) + (off & chunk_mask);
        uint32_t in_page = (uint32_t)(phys_off & 0x1fffu);
        uint32_t take = NAND_PAGE_BYTES - in_page;
        if (take > len)
            take = len;

        uint32_t lpn = (uint32_t)(phys_off >> 13);
        uintptr_t out_addr = (uintptr_t)out;
        if (in_page == 0u && take == NAND_PAGE_BYTES && g_data_aes_mode >= 0 &&
            (out_addr & 63u) == 0u && out_addr >= 0x8000'0000u && out_addr <= 0x9f5f'e000u) {
            if (!yaftl_read_lpn_direct(lpn, out))
                return false;
        } else {
            const page_buf_t *pg = yaftl_read_lpn_cached(lpn);
            if (pg == nullptr)
                return false;
            memcpy(out, pg->b + in_page, take);
        }
        out += take;
        off += take;
        len -= take;
    }
    return true;
}

// hfs+ journal replay
static inline uint16_t jnl16(const void *p, bool be) { return be ? be16(p) : le16(p); }
static inline uint32_t jnl32(const void *p, bool be) { return be ? be32(p) : le32(p); }
static inline uint64_t jnl64(const void *p, bool be) { return be ? be64(p) : le64(p); }

static uint32_t jnl_calc_checksum(const uint8_t *ptr, uint32_t len)
{
    uint32_t cksum = 0u;
    for (uint32_t i = 0u; i < len; i++)
        cksum = (cksum << 8) ^ (cksum + ptr[i]);
    return ~cksum;
}

static bool jnl_ring_read(uint64_t jnl_base_off,
                          uint64_t jh_size,
                          uint32_t jhdr_size,
                          uint64_t *cur,
                          uint32_t len,
                          void *dst)
{
    uint8_t *out = (uint8_t *)dst;
    uint64_t pos = *cur;
    while (len > 0u) {
        if (pos >= jh_size)
            pos = (uint64_t)jhdr_size;
        uint64_t avail = jh_size - pos;
        uint32_t take = (avail > len) ? len : (uint32_t)avail;
        if (!lwvm_read_part(jnl_base_off + pos, take, out))
            return false;
        out += take;
        pos += take;
        len -= take;
    }
    if (pos >= jh_size)
        pos = (uint64_t)jhdr_size;
    *cur = pos;
    return true;
}

static bool jnl_stage_block(uint64_t off, uint32_t size, const uint8_t *data)
{
    if (g_jnl_blk_cnt >= JNL_MAX_BLKS || size > JNL_POOL_SIZE - g_jnl_pool_used)
        return false;
    uint32_t poff = g_jnl_pool_used;
    memcpy(g_jnl_pool + poff, data, size);
    g_jnl_pool_used += size;
    g_jnl_blks[g_jnl_blk_cnt++] = (jnl_blk_t){.off = off, .size = size, .pool_off = poff};
    return true;
}

static void jnl_commit_staged(uint32_t saved_blk_cnt, uint32_t saved_pool_used)
{
    uint32_t total_cnt = g_jnl_blk_cnt;
    uint32_t committed_cnt = saved_blk_cnt;
    uint32_t write_off = saved_pool_used;

    for (uint32_t k = saved_blk_cnt; k < total_cnt; k++) {
        jnl_blk_t s = g_jnl_blks[k];
        bool merged = false;
        for (uint32_t i = 0u; i < committed_cnt; i++) {
            if (g_jnl_blks[i].off == s.off && g_jnl_blks[i].size == s.size) {
                uint32_t bpoff = g_jnl_blks[i].pool_off;
                memcpy(g_jnl_pool + bpoff, g_jnl_pool + s.pool_off, s.size);
                for (uint32_t j = i; j + 1u < committed_cnt; j++)
                    g_jnl_blks[j] = g_jnl_blks[j + 1u];
                g_jnl_blks[committed_cnt - 1u] =
                    (jnl_blk_t){.off = s.off, .size = s.size, .pool_off = bpoff};
                merged = true;
                break;
            }
        }
        if (!merged) {
            if (write_off != s.pool_off)
                memmove(g_jnl_pool + write_off, g_jnl_pool + s.pool_off, s.size);
            g_jnl_blks[committed_cnt++] =
                (jnl_blk_t){.off = s.off, .size = s.size, .pool_off = write_off};
            write_off += s.size;
        }
        if (s.off < g_jnl_min_off)
            g_jnl_min_off = s.off;
        if (s.off + s.size > g_jnl_max_end)
            g_jnl_max_end = s.off + s.size;
    }

    g_jnl_blk_cnt = committed_cnt;
    g_jnl_pool_used = write_off;
}

static void hfs_replay_journal(const uint8_t vh[512])
{
    g_jnl_blk_cnt = 0u;
    g_jnl_pool_used = 0u;
    g_jnl_min_off = 0xffff'ffff'ffff'ffffull;
    g_jnl_max_end = 0ull;

    uint32_t attrs = be32(vh + 0x04u), jib_blk = be32(vh + 0x0cu);
    if ((attrs & HFS_VOL_ATTR_JOURNALED) == 0u || jib_blk == 0u)
        return;

    uint8_t jib[180];
    if (!lwvm_read_part((uint64_t)jib_blk * g_hfs_block_size, (uint32_t)sizeof(jib), jib))
        return;

    uint32_t jib_flags = be32(jib + 0x00u);
    if ((jib_flags & HFS_JIB_IN_FS) == 0u || (jib_flags & (HFS_JIB_OTHER_DEV | HFS_JIB_NEED_INIT)))
        return;

    uint64_t jnl_off = be64(jib + 0x24u), jnl_size = be64(jib + 0x2cu);
    if (jnl_off > g_lwvm_part_size || jnl_size < 4096ull || jnl_size > g_lwvm_part_size - jnl_off)
        return;

    uint8_t jh_raw[44];
    if (!lwvm_read_part(jnl_off, (uint32_t)sizeof(jh_raw), jh_raw))
        return;

    bool jnl_be = (be32(jh_raw) == JNL_HDR_MAGIC && be32(jh_raw + 4u) == JNL_ENDIAN_MAGIC);
    if (!jnl_be && !(le32(jh_raw) == JNL_HDR_MAGIC && le32(jh_raw + 4u) == JNL_ENDIAN_MAGIC))
        return;

    uint64_t start = jnl64(jh_raw + 0x08u, jnl_be);
    uint64_t end = jnl64(jh_raw + 0x10u, jnl_be);
    uint64_t jh_size = jnl64(jh_raw + 0x18u, jnl_be);
    uint32_t blhdr_size = jnl32(jh_raw + 0x20u, jnl_be);
    uint32_t jh_cksum = jnl32(jh_raw + 0x24u, jnl_be);
    uint32_t jhdr_size = jnl32(jh_raw + 0x28u, jnl_be);

    wr32(jh_raw + 0x24u, 0u);
    if (jnl_calc_checksum(jh_raw, (uint32_t)sizeof(jh_raw)) != jh_cksum)
        return;

    if (jh_size != jnl_size || jhdr_size < 512u || jhdr_size > JNL_BLHDR_CAP ||
        (jhdr_size & (jhdr_size - 1u)) != 0u || blhdr_size < 32u || blhdr_size > JNL_BLHDR_CAP ||
        start < jhdr_size || start >= jh_size || end < jhdr_size || end >= jh_size ||
        start == end) {
        return;
    }

    uint64_t remaining = (start < end) ? (end - start) : ((jh_size - start) + (end - jhdr_size));
    uint64_t cur = start;

    while (remaining >= blhdr_size) {
        if (!jnl_ring_read(jnl_off, jh_size, jhdr_size, &cur, blhdr_size, g_jnl_blhdr_buf))
            break;
        remaining -= blhdr_size;

        uint16_t max_blocks = jnl16(g_jnl_blhdr_buf + 0x00u, jnl_be);
        uint16_t num_blocks = jnl16(g_jnl_blhdr_buf + 0x02u, jnl_be);
        uint32_t bytes_used = jnl32(g_jnl_blhdr_buf + 0x04u, jnl_be);
        uint32_t bl_cksum = jnl32(g_jnl_blhdr_buf + 0x08u, jnl_be);
        uint32_t bl_flags = jnl32(g_jnl_blhdr_buf + 0x0cu, jnl_be);

        wr32(g_jnl_blhdr_buf + 0x08u, 0u);
        if (jnl_calc_checksum(g_jnl_blhdr_buf, 32u) != bl_cksum)
            break;

        if (num_blocks == 0u || num_blocks > max_blocks ||
            16u + (uint32_t)num_blocks * 16u > blhdr_size || bytes_used < blhdr_size) {
            break;
        }

        uint32_t data_bytes = bytes_used - blhdr_size;
        if ((uint64_t)data_bytes > remaining)
            break;

        uint64_t data_start = cur, probe_cur = data_start;
        uint32_t sum_bsize = 0u;
        bool valid = true;

        for (uint16_t i = 1u; i < num_blocks; i++) {
            const uint8_t *bi = g_jnl_blhdr_buf + 16u + (uint32_t)i * 16u;
            uint64_t bnum = jnl64(bi + 0x00u, jnl_be);
            uint32_t bsize = jnl32(bi + 0x08u, jnl_be), bcksum = jnl32(bi + 0x0cu, jnl_be);

            if (bsize > JNL_TMP_CAP || bsize > data_bytes - sum_bsize) {
                valid = false;
                break;
            }
            if (bnum != 0xffff'ffff'ffff'ffffull) {
                if (bnum > g_lwvm_part_size / jhdr_size) {
                    valid = false;
                    break;
                }
                uint64_t boff = bnum * (uint64_t)jhdr_size;
                if (boff > g_lwvm_part_size || (uint64_t)bsize > g_lwvm_part_size - boff) {
                    valid = false;
                    break;
                }
            }
            if (!jnl_ring_read(jnl_off, jh_size, jhdr_size, &probe_cur, bsize, g_jnl_tmp_blk) ||
                ((bl_flags & BLHDR_CHECK_CHECKSUMS) && bnum != 0xffff'ffff'ffff'ffffull &&
                 jnl_calc_checksum(g_jnl_tmp_blk, bsize) != bcksum)) {
                valid = false;
                break;
            }
            sum_bsize += bsize;
        }

        if (!valid || sum_bsize != data_bytes)
            break;

        uint32_t saved_blk_cnt = g_jnl_blk_cnt;
        uint32_t saved_pool_used = g_jnl_pool_used;
        uint64_t apply_cur = data_start;
        for (uint16_t i = 1u; i < num_blocks; i++) {
            const uint8_t *bi = g_jnl_blhdr_buf + 16u + (uint32_t)i * 16u;
            uint64_t bnum = jnl64(bi + 0x00u, jnl_be);
            uint32_t bsize = jnl32(bi + 0x08u, jnl_be);

            if (!jnl_ring_read(jnl_off, jh_size, jhdr_size, &apply_cur, bsize, g_jnl_tmp_blk) ||
                (bnum != 0xffff'ffff'ffff'ffffull && bsize > 0u &&
                 !jnl_stage_block(bnum * (uint64_t)jhdr_size, bsize, g_jnl_tmp_blk))) {
                valid = false;
                break;
            }
        }
        if (!valid) {
            // Roll back staged transaction; committed entries and bounds were never mutated.
            g_jnl_blk_cnt = saved_blk_cnt;
            g_jnl_pool_used = saved_pool_used;
            break;
        }
        jnl_commit_staged(saved_blk_cnt, saved_pool_used);

        cur = probe_cur;
        remaining -= data_bytes;
    }
}

static bool hfs_read_part(uint64_t off, uint32_t len, void *dst)
{
    if (!lwvm_read_part(off, len, dst))
        return false;
    if (g_jnl_blk_cnt == 0u || len == 0u)
        return true;

    uint8_t *out = (uint8_t *)dst;
    uint64_t req_end = off + len;
    if (req_end <= g_jnl_min_off || off >= g_jnl_max_end)
        return true;
    for (uint32_t i = 0u; i < g_jnl_blk_cnt; i++) {
        uint64_t b_start = g_jnl_blks[i].off, b_end = b_start + g_jnl_blks[i].size;
        if (b_end <= off || b_start >= req_end)
            continue;
        uint64_t ov_start = (b_start > off) ? b_start : off;
        uint64_t ov_end = (b_end < req_end) ? b_end : req_end;
        memcpy(out + (uint32_t)(ov_start - off),
               g_jnl_pool + g_jnl_blks[i].pool_off + (uint32_t)(ov_start - b_start),
               (uint32_t)(ov_end - ov_start));
    }
    return true;
}

// hfs+
static void hfs_parse_fork(const uint8_t *p, uint32_t file_id, hfs_entry_t *out)
{
    out->size = be64(p + 0x00u);
    out->total_blocks = be32(p + 0x0cu);
    out->id = file_id;
    for (uint32_t i = 0u; i < HFS_MAX_EXTENTS; i++) {
        out->extents[i].start_block = be32(p + 0x10u + i * 8u);
        out->extents[i].block_count = be32(p + 0x14u + i * 8u);
    }
}

static bool hfs_read_fork_exact(const hfs_entry_t *fork, uint64_t off, uint32_t len, void *dst);

static bool hfs_read_btree_node(hfs_btree_t *bt, uint32_t node)
{
    if (bt->node_size < 14u || bt->node_size > NAND_PAGE_BYTES)
        return false;
    if (bt->cached_node == node)
        return true;
    if (!hfs_read_fork_exact(&bt->fork, (uint64_t)node * bt->node_size, bt->node_size, bt->buf)) {
        bt->cached_node = 0xffff'ffffu;
        return false;
    }
    if (be16(bt->buf + 10u) > (bt->node_size - 14u) / 2u) {
        bt->cached_node = 0xffff'ffffu;
        return false;
    }
    bt->cached_node = node;
    return true;
}

static const uint8_t *hfs_btree_rec(const hfs_btree_t *bt,
                                    uint32_t r,
                                    const uint8_t **kp_out,
                                    uint32_t *klen_out,
                                    uint32_t *rlen_out)
{
    if (bt->node_size < 14u || bt->node_size > NAND_PAGE_BYTES)
        return nullptr;
    uint32_t max_recs = (bt->node_size - 14u) / 2u;
    if (r >= max_recs)
        return nullptr;
    uint32_t off = be16(bt->buf + bt->node_size - 2u - r * 2u);
    if (off < 14u || off + 2u > bt->node_size)
        return nullptr;
    const uint8_t *kp = bt->buf + off;
    uint32_t klen = be16(kp);
    if (klen > bt->node_size - off - 2u)
        return nullptr;
    uint32_t rec_off = (off + 2u + klen + 1u) & ~1u;
    if (rec_off > bt->node_size)
        return nullptr;
    if (kp_out != nullptr)
        *kp_out = kp;
    if (klen_out != nullptr)
        *klen_out = klen;
    if (rlen_out != nullptr)
        *rlen_out = bt->node_size - rec_off;
    return bt->buf + rec_off;
}

static uint32_t hfs_btree_find_leaf(hfs_btree_t *bt,
                                    int (*cmp_key)(const uint8_t *kp,
                                                   uint32_t klen,
                                                   const void *ctx),
                                    const void *ctx)
{
    if (bt->root_node == 0u || bt->node_size < 14u || bt->node_size > NAND_PAGE_BYTES)
        return 0u;
    uint32_t cur = bt->root_node;
    for (uint32_t depth = 0u; depth < 16u; depth++) {
        if (!hfs_read_btree_node(bt, cur))
            return 0u;
        uint8_t kind = bt->buf[8];
        uint16_t num_recs = be16(bt->buf + 10u);
        if (num_recs == 0u)
            return 0u;
        if (kind == 0xffu)
            return cur;
        if (kind != 0u)
            return 0u;

        uint32_t lo = 0u, hi = num_recs;
        while (lo < hi) {
            uint32_t mid = lo + ((hi - lo) >> 1);
            const uint8_t *kp = nullptr;
            uint32_t klen = 0u;
            if (hfs_btree_rec(bt, mid, &kp, &klen, nullptr) == nullptr)
                return 0u;
            if (cmp_key(kp, klen, ctx) <= 0)
                lo = mid + 1u;
            else
                hi = mid;
        }
        if (lo == 0u)
            return 0u;
        uint32_t rlen = 0u;
        const uint8_t *child_rec = hfs_btree_rec(bt, lo - 1u, nullptr, nullptr, &rlen);
        if (child_rec == nullptr || rlen < 4u)
            return 0u;
        uint32_t best_child = be32(child_rec);
        if (best_child == 0u)
            return 0u;
        cur = best_child;
    }
    return 0u;
}

static int hfs_cmp_ext_key(const uint8_t *kp, uint32_t klen, const void *ctx)
{
    if (klen < 10u)
        return -1;
    const hfs_ext_key_t *k = (const hfs_ext_key_t *)ctx;
    uint32_t fid = be32(kp + 4u);
    if (fid != k->file_id)
        return (fid < k->file_id) ? -1 : 1;
    if (kp[2] != 0u)
        return 1;
    uint32_t sblk = be32(kp + 8u);
    return (sblk < k->file_blk) ? -1 : (sblk > k->file_blk);
}

static bool hfs_lookup_overflow_extent(uint32_t file_id,
                                       uint32_t file_blk,
                                       fs_extent_t *out_ext,
                                       uint32_t *out_start_blk)
{
    hfs_ext_key_t key = {file_id, file_blk};
    if (hfs_btree_find_leaf(&g_hfs_ext, hfs_cmp_ext_key, &key) == 0u)
        return false;

    uint16_t num_recs = be16(g_hfs_ext.buf + 10u);
    for (uint16_t r = 0u; r < num_recs; r++) {
        const uint8_t *kp = nullptr;
        uint32_t klen = 0u, rlen = 0u;
        const uint8_t *rec = hfs_btree_rec(&g_hfs_ext, r, &kp, &klen, &rlen);
        if (rec == nullptr || klen < 10u || rlen < HFS_MAX_EXTENTS * 8u)
            continue;
        if (kp[2] != 0u || be32(kp + 4u) != file_id)
            continue;
        uint64_t acc = be32(kp + 8u);
        for (uint32_t i = 0u; i < HFS_MAX_EXTENTS; i++) {
            uint32_t sb = be32(rec + i * 8u), bc = be32(rec + i * 8u + 4u);
            if (bc == 0u)
                break;
            if ((uint64_t)file_blk >= acc && (uint64_t)file_blk < acc + bc) {
                if (acc > 0xffff'ffffull)
                    return false;
                *out_ext = (fs_extent_t){.start_block = sb, .block_count = bc};
                *out_start_blk = (uint32_t)acc;
                return true;
            }
            acc += bc;
        }
    }
    return false;
}

static bool hfs_read_fork_range(uint32_t file_id,
                                uint64_t logical_size,
                                const fs_extent_t extents[HFS_MAX_EXTENTS],
                                uint64_t off,
                                uint32_t len,
                                void *dst,
                                uint32_t *out_read)
{
    if (off >= logical_size || len == 0u) {
        if (out_read != nullptr)
            *out_read = 0u;
        return true;
    }
    uint64_t rem64 = logical_size - off;
    if ((uint64_t)len > rem64)
        len = (uint32_t)rem64;

    uint8_t *out = (uint8_t *)dst;
    uint32_t total_got = 0u;

    while (len > 0u) {
        uint32_t cur_blk = (uint32_t)(off / g_hfs_block_size);
        uint32_t in_blk = (uint32_t)(off % g_hfs_block_size);
        uint64_t acc64 = 0ull;
        uint32_t acc = 0u;
        fs_extent_t ext = {};
        bool matched = false;

        for (uint32_t i = 0u; i < HFS_MAX_EXTENTS && extents[i].block_count != 0u; i++) {
            if ((uint64_t)cur_blk < acc64 + extents[i].block_count) {
                ext = extents[i];
                acc = (uint32_t)acc64;
                matched = true;
                break;
            }
            acc64 += extents[i].block_count;
        }
        if (!matched &&
            (file_id == 3u || !hfs_lookup_overflow_extent(file_id, cur_blk, &ext, &acc)))
            return false;

        if (cur_blk < acc || cur_blk - acc >= ext.block_count)
            return false;
        uint32_t rel = cur_blk - acc;
        uint64_t disk_off = ((uint64_t)ext.start_block + rel) * g_hfs_block_size + in_blk;
        uint64_t avail = (uint64_t)(ext.block_count - rel) * g_hfs_block_size - in_blk;
        if (avail == 0ull)
            return false;
        uint32_t take = (avail > len) ? len : (uint32_t)avail;
        if (!hfs_read_part(disk_off, take, out))
            return false;

        out += take;
        off += take;
        len -= take;
        total_got += take;
    }
    if (out_read != nullptr)
        *out_read = total_got;
    return true;
}

static bool hfs_read_fork_exact(const hfs_entry_t *fork, uint64_t off, uint32_t len, void *dst)
{
    uint32_t got = 0u;
    return hfs_read_fork_range(fork->id, fork->size, fork->extents, off, len, dst, &got) &&
           (got == len);
}

static bool hfs_is_ignorable(uint16_t ch)
{
    return (ch >= 0x200cu && ch <= 0x200fu) || (ch >= 0x202au && ch <= 0x202eu) ||
           (ch >= 0x206au && ch <= 0x206fu) || ch == 0xfeffu;
}

static uint16_t hfs_fold_char(uint16_t ch)
{
    if (g_hfs_key_cmp != 0xcfu)
        return ch;
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 0x00c0u && ch <= 0x00d6u) ||
        (ch >= 0x00d8u && ch <= 0x00deu) || (ch >= 0x0391u && ch <= 0x03a1u) ||
        (ch >= 0x03a3u && ch <= 0x03abu) || (ch >= 0x0410u && ch <= 0x042fu)) {
        return (uint16_t)(ch + 0x20u);
    }
    if (ch >= 0x0400u && ch <= 0x040fu)
        return (uint16_t)(ch + 0x50u);
    if ((ch >= 0x0100u && ch <= 0x012eu && (ch & 1u) == 0u) ||
        (ch >= 0x0132u && ch <= 0x0136u && (ch & 1u) == 0u) ||
        (ch >= 0x0139u && ch <= 0x0147u && (ch & 1u) == 1u) ||
        (ch >= 0x014au && ch <= 0x0176u && (ch & 1u) == 0u) ||
        (ch >= 0x0179u && ch <= 0x017du && (ch & 1u) == 1u)) {
        return (uint16_t)(ch + 1u);
    }
    if (ch == 0x0178u)
        return 0x00ffu;
    return ch;
}

static bool utf8_next_u16(const char *s, uint32_t len, uint32_t *idx, uint16_t *pending_low, uint16_t *out)
{
    if (*pending_low != 0u) {
        *out = *pending_low;
        *pending_low = 0u;
        return true;
    }
    uint32_t i = *idx;
    if (i >= len)
        return false;
    uint8_t b0 = (uint8_t)s[i];
    if (b0 < 0x80u) {
        *idx = i + 1u;
        *out = (uint16_t)b0;
        return true;
    }
    if ((b0 & 0xe0u) == 0xc0u && i + 1u < len) {
        uint8_t b1 = (uint8_t)s[i + 1u];
        if ((b1 & 0xc0u) == 0x80u) {
            uint32_t cp = ((uint32_t)(b0 & 0x1fu) << 6) | (b1 & 0x3fu);
            if (cp >= 0x80u) {
                *idx = i + 2u;
                *out = (uint16_t)cp;
                return true;
            }
        }
    } else if ((b0 & 0xf0u) == 0xe0u && i + 2u < len) {
        uint8_t b1 = (uint8_t)s[i + 1u], b2 = (uint8_t)s[i + 2u];
        if ((b1 & 0xc0u) == 0x80u && (b2 & 0xc0u) == 0x80u) {
            uint32_t cp =
                ((uint32_t)(b0 & 0x0fu) << 12) | ((uint32_t)(b1 & 0x3fu) << 6) | (b2 & 0x3fu);
            if (cp >= 0x800u && !(cp >= 0xd800u && cp <= 0xdfffu)) {
                *idx = i + 3u;
                *out = (uint16_t)cp;
                return true;
            }
        }
    } else if ((b0 & 0xf8u) == 0xf0u && i + 3u < len) {
        uint8_t b1 = (uint8_t)s[i + 1u], b2 = (uint8_t)s[i + 2u], b3 = (uint8_t)s[i + 3u];
        if ((b1 & 0xc0u) == 0x80u && (b2 & 0xc0u) == 0x80u && (b3 & 0xc0u) == 0x80u) {
            uint32_t cp = ((uint32_t)(b0 & 0x07u) << 18) | ((uint32_t)(b1 & 0x3fu) << 12) |
                          ((uint32_t)(b2 & 0x3fu) << 6) | (b3 & 0x3fu);
            if (cp >= 0x10000u && cp <= 0x10ffffu) {
                cp -= 0x10000u;
                *idx = i + 4u;
                *out = (uint16_t)(0xd800u + (cp >> 10));
                *pending_low = (uint16_t)(0xdc00u + (cp & 0x3ffu));
                return true;
            }
        }
    }
    *idx = i + 1u;
    *out = 0xfffdu;
    return true;
}

static void utf16be_to_utf8(const uint8_t *src_be, uint32_t u16_len, char *dst, uint32_t cap)
{
    if (cap == 0u)
        return;
    uint32_t out = 0u;
    for (uint32_t i = 0u; i < u16_len && out + 1u < cap; i++) {
        uint16_t ch = be16(src_be + i * 2u);
        if (ch < 0x80u) {
            dst[out++] = (char)ch;
        } else if (ch < 0x800u) {
            if (out + 2u >= cap)
                break;
            dst[out++] = (char)(0xc0u | ((uint32_t)ch >> 6));
            dst[out++] = (char)(0x80u | (ch & 0x3fu));
        } else {
            if (out + 3u >= cap)
                break;
            dst[out++] = (char)(0xe0u | ((uint32_t)ch >> 12));
            dst[out++] = (char)(0x80u | (((uint32_t)ch >> 6) & 0x3fu));
            dst[out++] = (char)(0x80u | (ch & 0x3fu));
        }
    }
    dst[out] = '\0';
}

static int hfs_cmp_cat_key(const uint8_t *kp, uint32_t klen, const void *ctx)
{
    if (klen < 6u)
        return -1;
    const hfs_cat_key_t *k = (const hfs_cat_key_t *)ctx;
    uint32_t k_pid = be32(kp + 2u);
    if (k_pid != k->pid)
        return (k_pid < k->pid) ? -1 : 1;

    uint16_t k_nlen = be16(kp + 6u);
    if (6u + (uint32_t)k_nlen * 2u > klen)
        return -1;
    uint32_t ki = 0u, ti = 0u;
    uint16_t pending_low = 0u;
    for (;;) {
        bool has_k = false, has_t = false;
        uint16_t kc = 0u, tc = 0u;
        while (ki < k_nlen) {
            uint16_t raw = be16(kp + 8u + ki * 2u);
            ki++;
            if (g_hfs_key_cmp == 0xcfu && hfs_is_ignorable(raw))
                continue;
            kc = hfs_fold_char(raw);
            has_k = true;
            break;
        }
        while (utf8_next_u16(k->name, k->len, &ti, &pending_low, &tc)) {
            if (g_hfs_key_cmp == 0xcfu && hfs_is_ignorable(tc))
                continue;
            tc = hfs_fold_char(tc);
            has_t = true;
            break;
        }
        if (!has_k || !has_t) {
            if (!has_k && !has_t)
                return 0;
            return !has_k ? -1 : 1;
        }
        if (kc != tc)
            return (kc < tc) ? -1 : 1;
    }
}

static bool hfs_decode_cat_rec(const uint8_t *rec, uint32_t rlen, hfs_entry_t *out)
{
    if (rec == nullptr || rlen < 2u)
        return false;
    uint16_t rtype = be16(rec);
    memset_explicit(out, 0, (uint32_t)sizeof(*out));
    if (rtype == 1u) {
        if (rlen < 0x2cu)
            return false;
        out->type = FS_TYPE_DIR;
        out->id = be32(rec + 8u);
        out->valence = be32(rec + 4u);
        out->mode = be16(rec + 0x2au);
        return true;
    }
    if (rtype == 2u) {
        if (rlen < 0x58u + 0x50u)
            return false;
        uint16_t mode = be16(rec + 0x2au);
        out->type = ((mode & 0xf000u) == 0xa000u) ? FS_TYPE_SYMLINK : FS_TYPE_FILE;
        out->mode = mode;
        hfs_parse_fork(rec + 0x58u, be32(rec + 8u), out);
        return true;
    }
    return false;
}

static const uint8_t *hfs_cat_find_rec(const hfs_cat_key_t *key, uint32_t *out_rlen)
{
    if (hfs_btree_find_leaf(&g_hfs_cat, hfs_cmp_cat_key, key) == 0u)
        return nullptr;
    uint16_t num_recs = be16(g_hfs_cat.buf + 10u);
    uint32_t lo = 0u, hi = num_recs;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        const uint8_t *kp = nullptr;
        uint32_t klen = 0u, rlen = 0u;
        const uint8_t *rec = hfs_btree_rec(&g_hfs_cat, mid, &kp, &klen, &rlen);
        if (rec == nullptr)
            return nullptr;
        int cmp = hfs_cmp_cat_key(kp, klen, key);
        if (cmp == 0) {
            if (out_rlen != nullptr)
                *out_rlen = rlen;
            return rec;
        }
        if (cmp < 0)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return nullptr;
}

static bool hfs_lookup_entry(uint32_t parent_id,
                             const char *name,
                             uint32_t name_len,
                             hfs_entry_t *out)
{
    hfs_cat_key_t key = {name, parent_id, name_len};
    uint32_t rlen = 0u;
    const uint8_t *rec = hfs_cat_find_rec(&key, &rlen);
    return rec != nullptr && hfs_decode_cat_rec(rec, rlen, out);
}

static bool hfs_resolve_path(const char *path, bool follow_last, hfs_entry_t *out)
{
    if (!g_fs_ready || path == nullptr || path[0] == '\0')
        return false;
    uint32_t plen = strlen(path);
    if (plen >= sizeof(g_path_work))
        return false;
    memcpy(g_path_work, path, plen + 1u);

    uint32_t dir_stack[16] = {2u};
    uint32_t sp = 0u, pos = 0u, sym_depth = 0u;

    hfs_entry_t cur;
    memset_explicit(&cur, 0, (uint32_t)sizeof(cur));
    cur.id = 2u;
    cur.type = FS_TYPE_DIR;
    cur.mode = 0o40755u;

    for (;;) {
        while (g_path_work[pos] == '/')
            pos++;
        if (g_path_work[pos] == '\0') {
            *out = cur;
            return true;
        }
        if (cur.type != FS_TYPE_DIR)
            return false;

        uint32_t seg_start = pos;
        while (g_path_work[pos] != '\0' && g_path_work[pos] != '/')
            pos++;
        uint32_t seg_len = pos - seg_start;
        bool had_slash = (g_path_work[pos] == '/');
        while (g_path_work[pos] == '/')
            pos++;
        bool is_last = (g_path_work[pos] == '\0');

        if (seg_len == 1u && g_path_work[seg_start] == '.')
            continue;
        if (seg_len == 2u && g_path_work[seg_start] == '.' && g_path_work[seg_start + 1u] == '.') {
            if (sp > 0u)
                sp--;
            memset_explicit(&cur, 0, (uint32_t)sizeof(cur));
            cur.id = dir_stack[sp];
            cur.type = FS_TYPE_DIR;
            cur.mode = 0o40755u;
            continue;
        }

        hfs_entry_t next;
        if (!hfs_lookup_entry(dir_stack[sp], g_path_work + seg_start, seg_len, &next))
            return false;

        if (next.type == FS_TYPE_SYMLINK && (!is_last || follow_last || had_slash)) {
            if (sym_depth >= HFS_SYMLINK_MAX_DEPTH || next.size == 0ull || next.size >= 256ull)
                return false;
            uint32_t tlen = 0u;
            char target[256];
            if (!hfs_read_fork_range(
                    next.id, next.size, next.extents, 0ull, (uint32_t)next.size, target, &tlen) ||
                tlen == 0u) {
                return false;
            }
            for (uint32_t i = 0u; i < tlen; i++) {
                if (target[i] == '\0')
                    return false;
            }

            uint32_t rem_len = strlen(g_path_work + pos);
            uint32_t prefix = (rem_len > 0u || had_slash) ? (tlen + 1u) : tlen;
            if (prefix + rem_len + 1u > sizeof(g_path_work))
                return false;

            if (rem_len > 0u) {
                for (uint32_t i = 0u; i <= rem_len; i++) {
                    uint32_t idx = (prefix > pos) ? (rem_len - i) : i;
                    g_path_work[prefix + idx] = g_path_work[pos + idx];
                }
                g_path_work[tlen] = '/';
            } else if (had_slash) {
                g_path_work[tlen] = '/';
                g_path_work[tlen + 1u] = '\0';
            } else {
                g_path_work[tlen] = '\0';
            }
            memcpy(g_path_work, target, tlen);

            if (target[0] == '/') {
                sp = 0u;
                dir_stack[0] = 2u;
            }
            cur.id = dir_stack[sp];
            cur.type = FS_TYPE_DIR;
            pos = 0u;
            sym_depth++;
            continue;
        }

        cur = next;
        if (cur.type == FS_TYPE_DIR) {
            if (sp + 1u >= countof(dir_stack))
                return false;
            dir_stack[++sp] = cur.id;
        }
        if (is_last) {
            if (had_slash && cur.type != FS_TYPE_DIR)
                return false;
            *out = cur;
            return true;
        }
    }
}

static bool hfs_open_btree(const uint8_t *fork_raw, uint32_t id, hfs_btree_t *bt, uint8_t hdr[512])
{
    memset_explicit(&bt->fork, 0, (uint32_t)sizeof(bt->fork));
    hfs_parse_fork(fork_raw, id, &bt->fork);
    bt->cached_node = 0xffff'ffffu;
    bt->root_node = 0u;
    bt->node_size = 0u;
    if (!hfs_read_fork_exact(&bt->fork, 0ull, 512u, hdr))
        return false;
    bt->root_node = be32(hdr + 16u);
    bt->node_size = be16(hdr + 32u);
    if (bt->node_size < 512u || bt->node_size > NAND_PAGE_BYTES ||
        (bt->node_size & (bt->node_size - 1u)) != 0u) {
        bt->root_node = 0u;
        bt->node_size = 0u;
        return false;
    }
    return true;
}

static bool hfs_read_vh(uint8_t vh[512], uint16_t *out_sig)
{
    if (!hfs_read_part(0x400ull, 512u, vh))
        return false;
    uint16_t sig = be16(vh);
    uint32_t bsz = be32(vh + 0x28u);
    if ((sig != 0x482bu && sig != 0x4858u) || bsz < 512u || (bsz & (bsz - 1u)) != 0u)
        return false;
    g_hfs_block_size = bsz;
    *out_sig = sig;
    return true;
}

static bool hfs_open()
{
    uint8_t vh[512], hdr_node[512];
    uint16_t sig = 0u;
    if (!hfs_read_vh(vh, &sig))
        return false;

    hfs_replay_journal(vh);
    if (g_jnl_blk_cnt > 0u && !hfs_read_vh(vh, &sig))
        return false;

    if (!hfs_open_btree(vh + 0xc0u, 3u, &g_hfs_ext, hdr_node))
        g_hfs_ext.root_node = 0u;
    if (!hfs_open_btree(vh + 0x110u, 4u, &g_hfs_cat, hdr_node))
        return false;
    g_hfs_key_cmp = (sig == 0x482bu) ? 0xcfu : hdr_node[51u];

    memcpy(g_hfs_vol_name, "HFS+", 5u);
    hfs_cat_key_t root_key = {"", 2u, 0u};
    uint32_t rlen = 0u;
    const uint8_t *rec = hfs_cat_find_rec(&root_key, &rlen);
    if (rec != nullptr && rlen >= 10u && be16(rec) == 3u) {
        uint32_t nlen = be16(rec + 8u);
        if (10u + nlen * 2u <= rlen)
            utf16be_to_utf8(rec + 10u, nlen, g_hfs_vol_name, (uint32_t)sizeof(g_hfs_vol_name));
    }
    return true;
}

// fpart syscfg
static bool fpart_read_special_block(uint32_t blk,
                                     uint32_t pages_per_blk,
                                     const uint8_t sig[16],
                                     uint8_t *out_data,
                                     uint32_t max_len,
                                     uint32_t *out_len,
                                     uint32_t out_hdr_reserved[8])
{
    constexpr uint32_t HDR_SIZE = 0x38u;
    uint32_t clean_pages = 0u, hw_errors = 0u;

    for (uint32_t pg = 0u; pg < pages_per_blk && clean_pages < 3u && hw_errors < 2u; pg++) {
        uint64_t np64 = (uint64_t)blk * pages_per_blk + pg;
        if (np64 >= (1ull << 24))
            break;
        uint32_t nand_page = (uint32_t)np64;
        uint32_t st = fmi_read_sectors_raw(0u, nand_page, 8u, g_dma->scratch[0].b, g_dma->meta);
        if (st == FMI_READ_BLANK) {
            clean_pages++;
            g_syscfg_diag.cnt_blank++;
            continue;
        }
        if (st != FMI_READ_OK) {
            hw_errors++;
            g_syscfg_diag.cnt_err++;
            continue;
        }
        g_syscfg_diag.cnt_ok++;

        bool whitened = false;
        if (memcmp(g_dma->scratch[0].b, sig, 16u)) {
            uint32_t probe[4] = {
                g_dma->scratch[0].w[0],
                g_dma->scratch[0].w[1],
                g_dma->scratch[0].w[2],
                g_dma->scratch[0].w[3],
            };
            decrypt_data_words(probe, 4u, nand_page, 0u, DATA_AES_WHT_CBC_PPN);
            if (memcmp(probe, sig, 16u)) {
                if (g_syscfg_diag.sample_blk == 0xffff'ffffu) {
                    g_syscfg_diag.sample_blk = blk;
                    g_syscfg_diag.sample_w0 = probe[0];
                }
                continue;
            }
            decrypt_data_words(
                g_dma->scratch[0].w, NAND_PAGE_WORDS, nand_page, 0u, DATA_AES_WHT_CBC_PPN);
            whitened = true;
        }

        if (out_hdr_reserved != nullptr) {
            for (uint32_t i = 0u; i < 8u; i++)
                out_hdr_reserved[i] = le32(g_dma->scratch[0].b + 0x14u + i * 4u);
        }

        uint32_t flash_size = le32(g_dma->scratch[0].b + 0x34u);
        uint32_t to_copy = (flash_size < max_len) ? flash_size : max_len;
        if (out_data == nullptr || to_copy == 0u) {
            if (out_len != nullptr)
                *out_len = flash_size;
            return true;
        }

        uint32_t first_take = NAND_PAGE_BYTES - HDR_SIZE;
        if (first_take > to_copy)
            first_take = to_copy;
        memcpy(out_data, g_dma->scratch[0].b + HDR_SIZE, first_take);
        uint32_t copied = first_take, cur_pg = pg + 1u;

        while (copied < to_copy && cur_pg < pages_per_blk) {
            uint64_t next_np64 = (uint64_t)blk * pages_per_blk + cur_pg++;
            if (next_np64 >= (1ull << 24))
                return false;
            uint32_t np = (uint32_t)next_np64;
            if (fmi_read_sectors_raw(0u, np, 8u, g_dma->scratch[0].b, g_dma->meta) != FMI_READ_OK)
                return false;
            if (whitened)
                decrypt_data_words(
                    g_dma->scratch[0].w, NAND_PAGE_WORDS, np, 0u, DATA_AES_WHT_CBC_PPN);
            uint32_t take = to_copy - copied;
            if (take > NAND_PAGE_BYTES)
                take = NAND_PAGE_BYTES;
            memcpy(out_data + copied, g_dma->scratch[0].b, take);
            copied += take;
        }

        if (out_len != nullptr)
            *out_len = copied;
        return copied == to_copy;
    }
    return false;
}

static bool fpart_try_syscfg_at(uint32_t blk, uint32_t pages_per_blk)
{
    static constexpr uint8_t UNIQUE_SIG[17] = "DEVICEUNIQUEINFO"; // >=16

    uint32_t got = 0u;
    if (!fpart_read_special_block(
            blk, pages_per_blk, UNIQUE_SIG, g_syscfg_buf, SYSCFG_MAX_SIZE, &got, nullptr))
        return false;
    g_syscfg_diag.uniq_blk = blk;
    g_syscfg_diag.uniq_flash_sz = got;
    if (got >= 4u)
        g_syscfg_diag.uniq_magic = le32(g_syscfg_buf);
    if (got < SYSCFG_HDR_SIZE || le32(g_syscfg_buf) != 0x5343'6667u)
        return false;

    uint32_t sh_size = le32(g_syscfg_buf + 0x04u);
    uint32_t sh_max = le32(g_syscfg_buf + 0x08u);
    uint32_t key_cnt = le32(g_syscfg_buf + 0x14u);
    if (sh_max > 0u && sh_max < SYSCFG_HDR_SIZE)
        return false;
    if (sh_max > 0u && sh_max < got)
        got = sh_max;
    if (sh_size < SYSCFG_HDR_SIZE || key_cnt == 0u ||
        key_cnt > (got - SYSCFG_HDR_SIZE) / SYSCFG_ENTRY_SIZE)
        return false;

    g_syscfg_len = got;
    g_syscfg_keys = key_cnt;
    return true;
}

static void fpart_load_syscfg()
{
    static constexpr uint8_t BBT_SIG[16] = "DEVICEINFOBBT";

    uint32_t blocks_per_ce = le32(g_ptab + 0x210u);
    if (blocks_per_ce == 0u || blocks_per_ce > 65536u)
        blocks_per_ce = NAND_BLOCKS_PER_CE;
    uint32_t pages_per_blk = le32(g_ptab + 0x214u);
    if (pages_per_blk == 0u || pages_per_blk > 1024u)
        pages_per_blk = NAND_PAGES_PER_BLOCK;

    g_syscfg_diag.blocks_per_ce = blocks_per_ce;
    g_syscfg_diag.pages_per_blk = pages_per_blk;
    g_syscfg_diag.ce_split = g_ce_split_mode ? 1u : 0u;
    g_syscfg_diag.bbt_blk = 0xffff'ffffu;
    g_syscfg_diag.uniq_blk = 0xffff'ffffu;
    g_syscfg_diag.sample_blk = 0xffff'ffffu;

    uint32_t worst_last = (blocks_per_ce * 96u) / 100u;
    bool checked_bbt = false;

    for (uint32_t blk = blocks_per_ce; blk-- > worst_last;) {
        if (fpart_try_syscfg_at(blk, pages_per_blk))
            return;
        if (!checked_bbt) {
            uint32_t sp_blks[8] = {};
            if (fpart_read_special_block(
                    blk, pages_per_blk, BBT_SIG, nullptr, 0u, nullptr, sp_blks)) {
                checked_bbt = true;
                g_syscfg_diag.bbt_blk = blk;
                g_syscfg_diag.bbt_sp2 = sp_blks[2];
                g_syscfg_diag.bbt_sp3 = sp_blks[3];
                for (uint32_t idx = 2u; idx <= 3u; idx++) {
                    uint32_t ublk = sp_blks[idx] & 0xffffu;
                    if (ublk < blocks_per_ce && fpart_try_syscfg_at(ublk, pages_per_blk))
                        return;
                }
            }
        }
    }
}

static void fpart_ensure_syscfg()
{
    if (g_syscfg_loaded || !g_fs_ready)
        return;
    g_syscfg_loaded = true;
    fpart_load_syscfg();
}

// api
bool fs_init()
{
    g_dma = (dma_arena_t *)(void *)__builtin_align_up(g_dma_raw, 64);

    g_fs_ready = false;
    g_syscfg_len = g_syscfg_keys = 0u;
    g_syscfg_loaded = false;
    memset_explicit(&g_syscfg_diag, 0, (uint32_t)sizeof(g_syscfg_diag));
    g_jnl_blk_cnt = g_jnl_pool_used = 0u;
    g_jnl_min_off = 0xffff'ffff'ffff'ffffull;
    g_jnl_max_end = 0ull;
    g_fs_ready = h2fmi_hw_init() && fpart_init() && vsvfl_init() && yaftl_open() && lwvm_open() &&
                 hfs_open();
    return g_fs_ready;
}

bool fs_is_ready() { return g_fs_ready; }
uint32_t fs_nand_readid() { return g_nand_readid; }
uint32_t fs_syscfg_key_count()
{
    fpart_ensure_syscfg();
    return g_syscfg_keys;
}

bool fs_syscfg_find(uint32_t tag, const void **out_data, uint32_t *out_size)
{
    fpart_ensure_syscfg();
    for (uint32_t i = 0u; i < g_syscfg_keys; i++) {
        uint32_t off = SYSCFG_HDR_SIZE + i * SYSCFG_ENTRY_SIZE;
        if (off + SYSCFG_ENTRY_SIZE > g_syscfg_len)
            break;
        const uint8_t *e = g_syscfg_buf + off;
        uint32_t etag = le32(e);
        const void *data = nullptr;
        uint32_t size = 0u;
        if (etag == 0x434e'5442u) {
            if (le32(e + 4u) != tag)
                continue;
            size = le32(e + 8u);
            uint32_t doff = le32(e + 12u);
            if (doff > g_syscfg_len || size > g_syscfg_len - doff)
                return false;
            data = g_syscfg_buf + doff;
        } else if (etag == tag) {
            data = e + 4u;
            size = 16u;
        } else {
            continue;
        }
        if (out_data != nullptr)
            *out_data = data;
        if (out_size != nullptr)
            *out_size = size;
        return true;
    }
    return false;
}

uint32_t fs_syscfg_copy(uint32_t tag, void *dst, uint32_t max_len)
{
    const void *src = nullptr;
    uint32_t sz = 0u;
    if (!fs_syscfg_find(tag, &src, &sz) || src == nullptr)
        return 0u;
    uint32_t take = (sz < max_len) ? sz : max_len;
    if (dst != nullptr && take > 0u)
        memcpy(dst, src, take);
    return take;
}

void fs_syscfg_get_diag(fs_syscfg_diag_t *out)
{
    fpart_ensure_syscfg();
    if (out != nullptr)
        *out = g_syscfg_diag;
}

bool fs_get_info(fs_info_t *out)
{
    if (!g_fs_ready || out == nullptr)
        return false;
    memset_explicit(out, 0, (uint32_t)sizeof(*out));
    out->part_size = g_lwvm_part_size;
    out->block_size = g_hfs_block_size;
    out->page_size = NAND_PAGE_BYTES;
    out->data_vbs = g_vfl_data_vbs;
    out->idx_pages = g_yaftl_found_idx_pages;
    out->open_vbs = g_yaftl_open_vbs;
    out->aes_mode = (g_data_aes_mode >= 0) ? (uint32_t)g_data_aes_mode : 0u;
    memcpy(out->volume_name, g_hfs_vol_name, (uint32_t)sizeof(out->volume_name));
    return true;
}

static bool fs_stat_impl(const char *path, bool follow, fs_stat_t *out)
{
    hfs_entry_t ent;
    if (out == nullptr || !hfs_resolve_path(path, follow, &ent))
        return false;
    memset_explicit(out, 0, (uint32_t)sizeof(*out));
    out->size = ent.size;
    out->file_id = ent.id;
    out->valence = ent.valence;
    out->type = ent.type;
    out->mode = ent.mode;
    return true;
}

bool fs_stat(const char *path, fs_stat_t *out) { return fs_stat_impl(path, true, out); }
bool fs_lstat(const char *path, fs_stat_t *out) { return fs_stat_impl(path, false, out); }
bool fs_exists(const char *path)
{
    fs_stat_t st;
    return fs_stat(path, &st);
}
bool fs_is_file(const char *path)
{
    fs_stat_t st;
    return fs_stat(path, &st) && st.type == FS_TYPE_FILE;
}
bool fs_is_dir(const char *path)
{
    fs_stat_t st;
    return fs_stat(path, &st) && st.type == FS_TYPE_DIR;
}

bool fs_file_size(const char *path, uint64_t *out_size)
{
    fs_stat_t st;
    if (out_size == nullptr || !fs_stat(path, &st) || st.type != FS_TYPE_FILE)
        return false;
    *out_size = st.size;
    return true;
}

bool fs_readlink(const char *path, char *buf, uint32_t max_len, uint32_t *out_len)
{
    if (buf == nullptr || max_len == 0u || out_len == nullptr)
        return false;
    hfs_entry_t ent;
    uint32_t got = 0u;
    if (!hfs_resolve_path(path, false, &ent) || ent.type != FS_TYPE_SYMLINK ||
        !hfs_read_fork_range(ent.id, ent.size, ent.extents, 0ull, max_len - 1u, buf, &got)) {
        return false;
    }
    buf[got] = '\0';
    *out_len = got;
    return true;
}

bool fs_open(fs_file_t *file, const char *path)
{
    if (file == nullptr)
        return false;
    memset_explicit(file, 0, (uint32_t)sizeof(*file));
    hfs_entry_t ent;
    if (!hfs_resolve_path(path, true, &ent) || ent.type != FS_TYPE_FILE)
        return false;
    file->size = ent.size;
    file->file_id = ent.id;
    file->total_blocks = ent.total_blocks;
    file->type = ent.type;
    file->mode = ent.mode;
    file->valid = true;
    memcpy(file->extents, ent.extents, (uint32_t)sizeof(file->extents));
    return true;
}

bool fs_read(fs_file_t *file, void *buf, uint32_t len, uint32_t *out_read)
{
    if (file == nullptr || !file->valid || buf == nullptr || out_read == nullptr)
        return false;
    uint32_t got = 0u;
    if (!hfs_read_fork_range(file->file_id, file->size, file->extents, file->pos, len, buf, &got))
        return false;
    file->pos += got;
    *out_read = got;
    return true;
}

bool fs_seek(fs_file_t *file, uint64_t offset)
{
    if (file == nullptr || !file->valid || offset > file->size)
        return false;
    file->pos = offset;
    return true;
}

void fs_close(fs_file_t *file)
{
    if (file != nullptr)
        memset_explicit(file, 0, (uint32_t)sizeof(*file));
}

bool fs_read_at(const char *path, uint64_t offset, void *buf, uint32_t len, uint32_t *out_read)
{
    if (buf == nullptr || out_read == nullptr)
        return false;
    fs_file_t f;
    if (!fs_open(&f, path))
        return false;
    defer fs_close(&f);
    return fs_seek(&f, offset) && fs_read(&f, buf, len, out_read);
}

bool fs_read_file(const char *path, void *buf, uint32_t max_len, uint32_t *out_len)
{
    return fs_read_at(path, 0ull, buf, max_len, out_len);
}

bool fs_dir_open(fs_dir_t *dir, const char *path)
{
    if (dir == nullptr)
        return false;
    memset_explicit(dir, 0, (uint32_t)sizeof(*dir));
    hfs_entry_t ent;
    if (!hfs_resolve_path(path, true, &ent) || ent.type != FS_TYPE_DIR) {
        dir->done = true;
        return false;
    }
    hfs_cat_key_t key = {"", ent.id, 0u};
    uint32_t leaf = hfs_btree_find_leaf(&g_hfs_cat, hfs_cmp_cat_key, &key);
    if (leaf == 0u) {
        dir->done = true;
        return false;
    }
    dir->dir_id = ent.id;
    dir->cur_node = leaf;
    dir->started = true;
    return true;
}

bool fs_dir_next(fs_dir_t *dir, fs_dir_entry_t *out)
{
    if (!g_fs_ready || dir == nullptr || !dir->started || dir->done || out == nullptr)
        return false;

    uint32_t visited_nodes = 0u;
    while (dir->cur_node != 0u && visited_nodes < 4096u) {
        if (!hfs_read_btree_node(&g_hfs_cat, dir->cur_node) || g_hfs_cat.buf[8] != 0xffu)
            break;
        if (dir->cur_rec >= be16(g_hfs_cat.buf + 10u)) {
            uint32_t next_node = be32(g_hfs_cat.buf + 0u);
            if (next_node == dir->cur_node)
                break;
            dir->cur_node = next_node;
            dir->cur_rec = 0u;
            visited_nodes++;
            continue;
        }

        const uint8_t *kp = nullptr;
        uint32_t klen = 0u, rlen = 0u;
        const uint8_t *rec = hfs_btree_rec(&g_hfs_cat, dir->cur_rec++, &kp, &klen, &rlen);
        if (rec == nullptr || klen < 6u)
            continue;
        uint32_t k_pid = be32(kp + 2u);
        if (k_pid < dir->dir_id)
            continue;
        if (k_pid > dir->dir_id)
            break;

        hfs_entry_t ent;
        if (!hfs_decode_cat_rec(rec, rlen, &ent))
            continue;

        uint32_t nlen = be16(kp + 6u);
        if (6u + nlen * 2u > klen)
            continue;
        memset_explicit(out, 0, (uint32_t)sizeof(*out));
        utf16be_to_utf8(kp + 8u, nlen, out->name, (uint32_t)sizeof(out->name));
        out->parent_id = k_pid;
        out->file_id = ent.id;
        out->mode = ent.mode;
        out->type = ent.type;
        out->size = ent.size;
        return true;
    }

    dir->done = true;
    return false;
}

bool fs_list_dir(const char *path, fs_dir_cb_t cb, void *ctx)
{
    fs_dir_t dir;
    if (cb == nullptr || !fs_dir_open(&dir, path))
        return false;
    for (fs_dir_entry_t ent; fs_dir_next(&dir, &ent);)
        if (!cb(&ent, ctx))
            break;
    return true;
}
