#include <config.h>
#include <io.h>

static char g_cfg_buf[4096];

static void cfg_memzero(void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    for (uint32_t i = 0u; i < len; i++) {
        p[i] = 0u;
    }
}

static bool cfg_is_space(char c) { return c == ' ' || c == '\t'; }

static char cfg_lower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

uint32_t config_str_len(const char *s)
{
    uint32_t n = 0u;
    if (s == nullptr) {
        return 0u;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

void config_str_copy(char *dst, uint32_t cap, const char *src)
{
    if (dst == nullptr || cap == 0u) {
        return;
    }
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    uint32_t i = 0u;
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

bool config_str_eq_ci(const char *a, const char *b)
{
    if (a == nullptr || b == nullptr) {
        return false;
    }
    uint32_t i = 0u;
    while (a[i] != '\0' && b[i] != '\0') {
        if (cfg_lower(a[i]) != cfg_lower(b[i])) {
            return false;
        }
        i++;
    }
    return a[i] == b[i];
}

static int cfg_str_cmp_ci(const char *a, const char *b)
{
    uint32_t i = 0u;
    while (a[i] != '\0' && b[i] != '\0') {
        char ca = cfg_lower(a[i]);
        char cb = cfg_lower(b[i]);
        if (ca != cb) {
            return ((uint8_t)ca < (uint8_t)cb) ? -1 : 1;
        }
        i++;
    }
    if (a[i] == b[i]) {
        return 0;
    }
    return ((uint8_t)a[i] < (uint8_t)b[i]) ? -1 : 1;
}

static void cfg_swap_entries(boot_entry_t *a, boot_entry_t *b)
{
    uint8_t *pa = (uint8_t *)a;
    uint8_t *pb = (uint8_t *)b;
    for (uint32_t i = 0u; i < (uint32_t)sizeof(*a); i++) {
        uint8_t t = pa[i];
        pa[i] = pb[i];
        pb[i] = t;
    }
}

static bool cfg_ends_with_ci(const char *s, const char *suffix)
{
    uint32_t sl = config_str_len(s);
    uint32_t xl = config_str_len(suffix);
    if (sl < xl) {
        return false;
    }
    return config_str_eq_ci(s + (sl - xl), suffix);
}

static bool cfg_parse_u32(const char *s, uint32_t *out)
{
    if (s == nullptr || *s == '\0' || out == nullptr) {
        return false;
    }
    uint32_t base = 10u;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16u;
        s += 2;
    }
    if (*s == '\0') {
        return false;
    }

    uint32_t val = 0u;
    while (*s != '\0') {
        uint32_t d = 0u;
        char c = *s;
        if (c >= '0' && c <= '9') {
            d = (uint32_t)(c - '0');
        } else if (base == 16u && c >= 'a' && c <= 'f') {
            d = (uint32_t)(c - 'a') + 10u;
        } else if (base == 16u && c >= 'A' && c <= 'F') {
            d = (uint32_t)(c - 'A') + 10u;
        } else {
            return false;
        }
        if (val > (0xffff'ffffu - d) / base) {
            return false;
        }
        val = val * base + d;
        s++;
    }
    *out = val;
    return true;
}

static bool cfg_parse_bool(const char *s, bool *out)
{
    if (config_str_eq_ci(s, "1") || config_str_eq_ci(s, "yes") || config_str_eq_ci(s, "true") ||
        config_str_eq_ci(s, "on")) {
        *out = true;
        return true;
    }
    if (config_str_eq_ci(s, "0") || config_str_eq_ci(s, "no") || config_str_eq_ci(s, "false") ||
        config_str_eq_ci(s, "off")) {
        *out = false;
        return true;
    }
    return false;
}

static void cfg_trim_inplace(char *s)
{
    uint32_t len = config_str_len(s);
    while (len > 0u && cfg_is_space(s[len - 1u])) {
        s[--len] = '\0';
    }
}

static bool cfg_read_text(const char *path, uint32_t *out_len)
{
    uint64_t fsize64 = 0ull;
    if (!io_fs_file_size(path, &fsize64) || fsize64 >= (uint64_t)sizeof(g_cfg_buf)) {
        return false;
    }
    uint32_t got = 0u;
    if (!io_fs_read_file(path, g_cfg_buf, (uint32_t)sizeof(g_cfg_buf) - 1u, &got)) {
        return false;
    }
    if (got >= (uint32_t)sizeof(g_cfg_buf)) {
        return false;
    }
    g_cfg_buf[got] = '\0';
    *out_len = got;
    return true;
}

static bool cfg_next_kv(char **cursor, char **out_key, char **out_val)
{
    char *p = *cursor;
    while (*p != '\0') {
        char *line = p;
        while (*p != '\0' && *p != '\n' && *p != '\r') {
            p++;
        }
        if (*p == '\r') {
            *p++ = '\0';
            if (*p == '\n') {
                p++;
            }
        } else if (*p == '\n') {
            *p++ = '\0';
        }

        while (cfg_is_space(*line)) {
            line++;
        }
        if (*line == '\0' || *line == '#') {
            continue;
        }

        char *key = line;
        while (*line != '\0' && !cfg_is_space(*line)) {
            line++;
        }
        if (*line != '\0') {
            *line++ = '\0';
        }
        while (cfg_is_space(*line)) {
            line++;
        }
        cfg_trim_inplace(line);

        *cursor = p;
        *out_key = key;
        *out_val = line;
        return true;
    }
    *cursor = p;
    return false;
}

static void cfg_parse_global(loader_cfg_t *cfg)
{
    uint32_t len = 0u;
    if (!io_fs_is_file("/loader/loader.conf") || !cfg_read_text("/loader/loader.conf", &len)) {
        return;
    }

    char *cur = g_cfg_buf;
    char *key = nullptr;
    char *val = nullptr;
    while (cfg_next_kv(&cur, &key, &val)) {
        if (config_str_eq_ci(key, "default")) {
            config_str_copy(cfg->default_id, (uint32_t)sizeof(cfg->default_id), val);
        } else if (config_str_eq_ci(key, "timeout")) {
            uint32_t t = 0u;
            if (cfg_parse_u32(val, &t)) {
                cfg->timeout_sec = (t > 300u) ? 300u : t;
            }
        } else if (config_str_eq_ci(key, "editor")) {
            bool b = false;
            if (cfg_parse_bool(val, &b)) {
                cfg->editor = b;
            }
        }
    }
}

static bool cfg_parse_entry(const char *filename, const char *full_path, boot_entry_t *out)
{
    uint32_t len = 0u;
    if (!cfg_read_text(full_path, &len)) {
        return false;
    }

    cfg_memzero(out, (uint32_t)sizeof(*out));
    out->type = BOOT_TYPE_RAW;
    config_str_copy(out->id, (uint32_t)sizeof(out->id), filename);

    uint32_t fn_len = config_str_len(filename);
    uint32_t stem_len = (fn_len > 5u) ? (fn_len - 5u) : fn_len;
    if (stem_len >= (uint32_t)sizeof(out->title)) {
        stem_len = (uint32_t)sizeof(out->title) - 1u;
    }
    for (uint32_t i = 0u; i < stem_len; i++) {
        out->title[i] = filename[i];
    }
    out->title[stem_len] = '\0';

    char *cur = g_cfg_buf;
    char *key = nullptr;
    char *val = nullptr;
    while (cfg_next_kv(&cur, &key, &val)) {
        if (config_str_eq_ci(key, "title")) {
            if (val[0] != '\0') {
                config_str_copy(out->title, (uint32_t)sizeof(out->title), val);
            }
        } else if (config_str_eq_ci(key, "type")) {
            if (config_str_eq_ci(val, "raw")) {
                out->type = BOOT_TYPE_RAW;
            } else if (config_str_eq_ci(val, "xnu") || config_str_eq_ci(val, "darwin") ||
                       config_str_eq_ci(val, "ios") || config_str_eq_ci(val, "mach-o")) {
                out->type = BOOT_TYPE_XNU;
            } else {
                out->type = BOOT_TYPE_UNKNOWN;
            }
        } else if (config_str_eq_ci(key, "kernel") || config_str_eq_ci(key, "bin")) {
            config_str_copy(out->kernel, (uint32_t)sizeof(out->kernel), val);
        } else if (config_str_eq_ci(key, "devicetree") || config_str_eq_ci(key, "device-tree") ||
                   config_str_eq_ci(key, "dt")) {
            config_str_copy(out->devicetree, (uint32_t)sizeof(out->devicetree), val);
        } else if (config_str_eq_ci(key, "ramdisk") || config_str_eq_ci(key, "initrd")) {
            config_str_copy(out->ramdisk, (uint32_t)sizeof(out->ramdisk), val);
        } else if (config_str_eq_ci(key, "options") || config_str_eq_ci(key, "bootargs")) {
            config_str_copy(out->bootargs, (uint32_t)sizeof(out->bootargs), val);
        } else if (config_str_eq_ci(key, "load_addr") || config_str_eq_ci(key, "load-addr") ||
                   config_str_eq_ci(key, "loadaddr")) {
            out->has_load_addr = cfg_parse_u32(val, &out->load_addr);
        } else if (config_str_eq_ci(key, "entry") || config_str_eq_ci(key, "entry_addr") ||
                   config_str_eq_ci(key, "entry-addr")) {
            out->has_entry_addr = cfg_parse_u32(val, &out->entry_addr);
        } else if (config_str_eq_ci(key, "quiesce_display") ||
                   config_str_eq_ci(key, "quiesce-display")) {
            bool b = false;
            if (cfg_parse_bool(val, &b)) {
                out->quiesce_display = b;
                out->has_quiesce_display = true;
            }
        } else if (config_str_eq_ci(key, "debug") || config_str_eq_ci(key, "debug-enabled") ||
                   config_str_eq_ci(key, "debug_enabled")) {
            bool b = false;
            if (cfg_parse_bool(val, &b)) {
                out->debug = b;
            }
        }
    }

    if (!out->has_quiesce_display) {
        out->quiesce_display = (out->type == BOOT_TYPE_RAW);
    }

    return out->kernel[0] != '\0';
}

static bool cfg_id_matches(const boot_entry_t *e, const char *pattern)
{
    if (pattern[0] == '\0') {
        return false;
    }
    if (config_str_eq_ci(e->id, pattern) || config_str_eq_ci(e->title, pattern)) {
        return true;
    }
    uint32_t id_len = config_str_len(e->id);
    if (id_len > 5u && cfg_ends_with_ci(e->id, ".conf")) {
        char stem[64];
        config_str_copy(stem, (uint32_t)sizeof(stem), e->id);
        stem[id_len - 5u] = '\0';
        if (config_str_eq_ci(stem, pattern)) {
            return true;
        }
    }
    return false;
}

void config_load_all(loader_cfg_t *cfg,
                     boot_entry_t *entries,
                     uint32_t max_entries,
                     uint32_t *out_count,
                     uint32_t *out_default_idx)
{
    cfg_memzero(cfg, (uint32_t)sizeof(*cfg));
    cfg->timeout_sec = 5u;
    cfg->editor = true;

    uint32_t count = 0u;

    if (io_fs_ready()) {
        cfg_parse_global(cfg);

        fs_dir_t dir;
        if (io_fs_dir_open(&dir, "/loader")) {
            fs_dir_entry_t dent;
            while (max_entries > 1u && count < (max_entries - 1u) && io_fs_dir_next(&dir, &dent)) {
                if (dent.name[0] == '.') {
                    continue;
                }
                if (config_str_eq_ci(dent.name, "loader.conf") ||
                    !cfg_ends_with_ci(dent.name, ".conf")) {
                    continue;
                }

                char full_path[320];
                config_str_copy(full_path, (uint32_t)sizeof(full_path), "/loader/");
                uint32_t pfx = config_str_len(full_path);
                config_str_copy(full_path + pfx, (uint32_t)sizeof(full_path) - pfx, dent.name);

                if (io_fs_is_file(full_path) &&
                    cfg_parse_entry(dent.name, full_path, &entries[count])) {
                    count++;
                }
            }
        }
    }

    for (uint32_t i = 0u; i < count; i++) {
        uint32_t min_idx = i;
        for (uint32_t j = i + 1u; j < count; j++) {
            if (cfg_str_cmp_ci(entries[j].id, entries[min_idx].id) < 0) {
                min_idx = j;
            }
        }
        if (min_idx != i) {
            cfg_swap_entries(&entries[i], &entries[min_idx]);
        }
    }

    if (count < max_entries) {
        boot_entry_t *rb = &entries[count++];
        cfg_memzero(rb, (uint32_t)sizeof(*rb));
        rb->type = BOOT_TYPE_REBOOT;
        config_str_copy(rb->id, (uint32_t)sizeof(rb->id), "reboot");
        config_str_copy(rb->title, (uint32_t)sizeof(rb->title), "Reboot to host OS");
    }

    uint32_t def_idx = 0u;
    if (cfg->default_id[0] != '\0') {
        for (uint32_t i = 0u; i < count; i++) {
            if (cfg_id_matches(&entries[i], cfg->default_id)) {
                def_idx = i;
                break;
            }
        }
    }

    *out_count = count;
    *out_default_idx = def_idx;
}
