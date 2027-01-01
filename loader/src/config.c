#include <config.h>
#include <io.h>

#include <stdcountof.h>
#include <string.h>

[[gnu::section(".noinit")]] static char g_cfg_buf[16384];

static inline bool cfg_is_space(char c) { return c == ' ' || c == '\t'; }

static bool cfg_match_any(const char *s, const char *const *words, size_t n)
{
    if (s == nullptr)
        return false;
    for (size_t i = 0u; i < n; i++)
        if (!strcasecmp(s, words[i]))
            return true;
    return false;
}

#define cfg_is(s, ...)                                                                             \
    ({                                                                                             \
        const char *const _w[] = {__VA_ARGS__};                                                    \
        cfg_match_any((s), _w, countof(_w));                                                       \
    })

static bool cfg_ends_with_ci(const char *s, const char *suffix)
{
    if (s == nullptr || suffix == nullptr)
        return false;
    size_t sl = strlen(s);
    size_t xl = strlen(suffix);
    return sl >= xl && !strcasecmp(s + (sl - xl), suffix);
}

static bool cfg_parse_u32(const char *s, uint32_t *out)
{
    if (s == nullptr || *s == '\0' || out == nullptr)
        return false;
    uint32_t base = 10u;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16u;
        s += 2;
    }
    if (*s == '\0')
        return false;

    uint32_t val = 0u;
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

static bool cfg_parse_bool(const char *s, bool *out)
{
    if (cfg_is(s, "1", "yes", "true", "on")) {
        *out = true;
        return true;
    }
    if (cfg_is(s, "0", "no", "false", "off")) {
        *out = false;
        return true;
    }
    return false;
}

static void cfg_unquote_inplace(char *s)
{
    size_t len = (s != nullptr) ? strlen(s) : 0u;
    if (len >= 2u &&
        ((s[0] == '"' && s[len - 1u] == '"') || (s[0] == '\'' && s[len - 1u] == '\''))) {
        memmove(s, s + 1u, len - 2u);
        s[len - 2u] = '\0';
    }
}

static bool cfg_read_text(const char *path)
{
    fs_file_t f;
    if (!io_fs_open(&f, path))
        return false;
    bool ok = false;
    if (f.size < sizeof(g_cfg_buf)) {
        uint32_t want = (uint32_t)f.size, got = 0u;
        ok = (want == 0u) || (io_fs_read(&f, g_cfg_buf, want, &got) && got == want);
        if (ok)
            g_cfg_buf[got] = '\0';
    }
    io_fs_close(&f);
    return ok;
}

static bool cfg_next_kv(char **cursor, char **out_key, char **out_val)
{
    char *p = *cursor;
    while (*p != '\0') {
        char *line = p;
        while (*p != '\0' && *p != '\n' && *p != '\r')
            p++;
        if (*p == '\r') {
            *p++ = '\0';
            if (*p == '\n')
                p++;
        } else if (*p == '\n') {
            *p++ = '\0';
        }

        while (cfg_is_space(*line))
            line++;
        if (*line == '\0' || *line == '#')
            continue;

        char *key = line;
        while (*line != '\0' && !cfg_is_space(*line))
            line++;
        if (*line != '\0')
            *line++ = '\0';
        while (cfg_is_space(*line))
            line++;

        char quote = '\0';
        for (char *s = line; *s != '\0'; s++) {
            if (quote == '\0' && (*s == '"' || *s == '\'')) {
                quote = *s;
            } else if (quote != '\0' && *s == quote) {
                quote = '\0';
            } else if (quote == '\0' && *s == '#' && s > line && cfg_is_space(s[-1])) {
                *s = '\0';
                break;
            }
        }

        size_t len = strlen(line);
        while (len > 0u && cfg_is_space(line[len - 1u]))
            line[--len] = '\0';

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
    if (!cfg_read_text("/loader/loader.conf"))
        return;

    char *cur = g_cfg_buf, *key = nullptr, *val = nullptr;
    while (cfg_next_kv(&cur, &key, &val)) {
        if (cfg_is(key, "default")) {
            cfg_unquote_inplace(val);
            strlcpy(cfg->default_id, val, (uint32_t)sizeof(cfg->default_id));
        } else if (cfg_is(key, "timeout")) {
            uint32_t t = 0u;
            if (cfg_parse_u32(val, &t))
                cfg->timeout_sec = (t > 300u) ? 300u : t;
        } else if (cfg_is(key, "editor")) {
            bool b = false;
            if (cfg_parse_bool(val, &b))
                cfg->editor = b;
        }
    }
}

static bool cfg_parse_entry(const char *filename, const char *full_path, boot_entry_t *out)
{
    if (filename == nullptr || full_path == nullptr || out == nullptr)
        return false;
    if (!cfg_read_text(full_path))
        return false;

    memset_explicit(out, 0, (uint32_t)sizeof(*out));
    out->type = BOOT_TYPE_RAW;
    strlcpy(out->id, filename, (uint32_t)sizeof(out->id));

    size_t fn_len = strlen(filename);
    size_t stem_len = (fn_len > 5u && cfg_ends_with_ci(filename, ".conf")) ? (fn_len - 5u) : fn_len;
    if (stem_len >= sizeof(out->title))
        stem_len = sizeof(out->title) - 1u;
    memcpy(out->title, filename, stem_len);
    out->title[stem_len] = '\0';

    char *cur = g_cfg_buf, *key = nullptr, *val = nullptr;
    while (cfg_next_kv(&cur, &key, &val)) {
        if (cfg_is(key, "title")) {
            cfg_unquote_inplace(val);
            if (val[0] != '\0')
                strlcpy(out->title, val, (uint32_t)sizeof(out->title));
        } else if (cfg_is(key, "type")) {
            if (cfg_is(val, "raw"))
                out->type = BOOT_TYPE_RAW;
            else if (cfg_is(val, "xnu", "darwin", "ios", "mach-o"))
                out->type = BOOT_TYPE_XNU;
            else if (cfg_is(val, "dfu", "kdfu"))
                out->type = BOOT_TYPE_DFU;
            else if (cfg_is(val, "recovery", "ibec"))
                out->type = BOOT_TYPE_RECOVERY;
            else if (cfg_is(val, "reboot"))
                out->type = BOOT_TYPE_REBOOT;
            else
                out->type = BOOT_TYPE_UNKNOWN;
        } else if (cfg_is(key, "kernel", "bin")) {
            cfg_unquote_inplace(val);
            strlcpy(out->kernel, val, (uint32_t)sizeof(out->kernel));
        } else if (cfg_is(key, "devicetree", "device-tree", "dt")) {
            cfg_unquote_inplace(val);
            strlcpy(out->devicetree, val, (uint32_t)sizeof(out->devicetree));
        } else if (cfg_is(key, "ramdisk", "initrd")) {
            cfg_unquote_inplace(val);
            strlcpy(out->ramdisk, val, (uint32_t)sizeof(out->ramdisk));
        } else if (cfg_is(key, "options", "bootargs")) {
            strlcpy(out->bootargs, val, (uint32_t)sizeof(out->bootargs));
        } else if (cfg_is(key, "splash")) {
            cfg_unquote_inplace(val);
            strlcpy(out->splash, val, (uint32_t)sizeof(out->splash));
        } else if (cfg_is(key, "load_addr", "load-addr", "loadaddr")) {
            uint32_t v = 0u;
            if (cfg_parse_u32(val, &v)) {
                out->load_addr = v;
                out->has_load_addr = true;
            }
        } else if (cfg_is(key, "entry", "entry_addr", "entry-addr")) {
            uint32_t v = 0u;
            if (cfg_parse_u32(val, &v)) {
                out->entry_addr = v;
                out->has_entry_addr = true;
            }
        } else if (cfg_is(key, "quiesce_display", "quiesce-display")) {
            bool b = false;
            if (cfg_parse_bool(val, &b)) {
                out->quiesce_display = b;
                out->has_quiesce_display = true;
            }
        } else if (cfg_is(key, "debug", "debug-enabled", "debug_enabled")) {
            bool b = false;
            if (cfg_parse_bool(val, &b))
                out->debug = b;
        }
    }

    if (!out->has_quiesce_display)
        out->quiesce_display = (out->type == BOOT_TYPE_RAW);

    if (out->type == BOOT_TYPE_UNKNOWN)
        return false;
    return out->type == BOOT_TYPE_DFU || out->type == BOOT_TYPE_RECOVERY ||
           out->type == BOOT_TYPE_REBOOT || out->kernel[0] != '\0';
}

static bool cfg_id_matches(const boot_entry_t *e, const char *pattern)
{
    if (e == nullptr || pattern == nullptr || pattern[0] == '\0')
        return false;
    if (!strcasecmp(e->id, pattern) || !strcasecmp(e->title, pattern))
        return true;

    size_t id_len = strlen(e->id);
    if (id_len > 5u && cfg_ends_with_ci(e->id, ".conf")) {
        char stem[64];
        strlcpy(stem, e->id, (uint32_t)sizeof(stem));
        if (id_len - 5u < sizeof(stem))
            stem[id_len - 5u] = '\0';
        return !strcasecmp(stem, pattern);
    }
    return false;
}

void config_load_all(loader_cfg_t *cfg,
                     boot_entry_t *entries,
                     uint32_t max_entries,
                     uint32_t *out_count,
                     uint32_t *out_default_idx)
{
    if (cfg == nullptr || entries == nullptr || out_count == nullptr || out_default_idx == nullptr)
        return;
    memset_explicit(cfg, 0, (uint32_t)sizeof(*cfg));
    cfg->timeout_sec = 5u;
    cfg->editor = true;

    uint32_t count = 0u;
    if (io_fs_ready()) {
        cfg_parse_global(cfg);

        fs_dir_t dir;
        if (io_fs_dir_open(&dir, "/loader")) {
            fs_dir_entry_t dent;
            while (max_entries > 3u && count < max_entries - 3u && io_fs_dir_next(&dir, &dent)) {
                if (dent.name[0] == '.' || !strcasecmp(dent.name, "loader.conf") ||
                    !cfg_ends_with_ci(dent.name, ".conf")) {
                    continue;
                }

                if (dent.type != FS_TYPE_FILE && dent.type != FS_TYPE_SYMLINK)
                    continue;
                char full_path[320] = "/loader/";
                strlcpy(full_path + 8u, dent.name, (uint32_t)(sizeof(full_path) - 8u));
                if (cfg_parse_entry(dent.name, full_path, &entries[count]))
                    count++;
            }
        }
    }

    for (uint32_t i = 0u; i < count; i++) {
        uint32_t min_idx = i;
        for (uint32_t j = i + 1u; j < count; j++)
            if (strcasecmp(entries[j].id, entries[min_idx].id) < 0)
                min_idx = j;
        if (min_idx != i) {
            boot_entry_t tmp = entries[i];
            entries[i] = entries[min_idx];
            entries[min_idx] = tmp;
        }
    }

    const struct {
        typeof(entries[0].type) type;
        const char *id;
        const char *title;
    } builtins[] = {
        {BOOT_TYPE_RECOVERY, "recovery", "Go to recovery"},
        {BOOT_TYPE_DFU, "dfu", "Go to DFU"},
        {BOOT_TYPE_REBOOT, "reboot", "Reboot to host OS"},
    };

    for (size_t i = 0u; i < countof(builtins) && count < max_entries; i++) {
        boot_entry_t *e = &entries[count++];
        memset_explicit(e, 0, (uint32_t)sizeof(*e));
        e->type = builtins[i].type;
        strlcpy(e->id, builtins[i].id, (uint32_t)sizeof(e->id));
        strlcpy(e->title, builtins[i].title, (uint32_t)sizeof(e->title));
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
