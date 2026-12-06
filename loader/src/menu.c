#include <glyph.h>
#include <hw_regs.h>
#include <io.h>
#include <menu.h>

constexpr uint32_t MENU_COLS = DISPLAY_WIDTH / FONT_W;
constexpr uint32_t MENU_ROWS = DISPLAY_HEIGHT / FONT_H;

constexpr uint32_t COLOR_WHITE = 0xffff'ffffu;
constexpr uint32_t COLOR_BLACK = 0xff00'0000u;
constexpr uint32_t COLOR_GRAY = 0xffb8'b8b8u;

constexpr uint32_t MENU_SCREEN_BG = COLOR_BLACK;
constexpr uint32_t MENU_SCREEN_FG = COLOR_WHITE;
constexpr uint32_t MENU_SEL_FG = COLOR_BLACK;
constexpr uint32_t MENU_SEL_BG = COLOR_GRAY;
constexpr uint32_t MENU_UNSEL_FG = COLOR_WHITE;
constexpr uint32_t MENU_UNSEL_BG = COLOR_BLACK;

constexpr uint32_t POLL_US = 1'000u;
constexpr uint32_t POWER_EDIT_MS = 600u;
constexpr uint32_t REPEAT_DELAY_MS = 350u;
constexpr uint32_t REPEAT_RATE_MS = 90u;

static void menu_move(uint32_t row0, uint32_t col0) { printf("\x1b[%u;%uH", row0 + 1u, col0 + 1u); }

static void menu_clear_line(uint32_t row0)
{
    io_set_color(MENU_SCREEN_FG, MENU_SCREEN_BG);
    printf("\x1b[%u;1H\x1b[2K", row0 + 1u);
}

static void menu_print_centered(uint32_t row0, const char *s, uint32_t fg, uint32_t bg)
{
    menu_clear_line(row0);
    uint32_t len = config_str_len(s);
    if (len > MENU_COLS) {
        len = MENU_COLS;
    }
    uint32_t col0 = (MENU_COLS - len) / 2u;
    menu_move(row0, col0);
    io_set_color(fg, bg);
    for (uint32_t i = 0u; i < len; i++) {
        putc(s[i]);
    }
}

static void menu_draw_entry(uint32_t base_row,
                            uint32_t box_col,
                            uint32_t box_w,
                            uint32_t idx,
                            const boot_entry_t *e,
                            bool selected)
{
    menu_move(base_row + idx, box_col);
    io_set_color(selected ? MENU_SEL_FG : MENU_UNSEL_FG, selected ? MENU_SEL_BG : MENU_UNSEL_BG);

    putc(' ');
    putc(' ');
    uint32_t tlen = config_str_len(e->title);
    uint32_t inner = box_w - 4u;
    if (tlen > inner) {
        tlen = inner;
    }
    for (uint32_t i = 0u; i < tlen; i++) {
        putc(e->title[i]);
    }
    for (uint32_t i = tlen; i < inner + 2u; i++) {
        putc(' ');
    }
}

static void menu_draw_status(uint32_t row0, bool autoboot, uint32_t rem_sec, const boot_entry_t *e)
{
    if (autoboot) {
        char buf[64];
        buf[0] = '\0';
        config_str_copy(buf, (uint32_t)sizeof(buf), "Boot in ");
        uint32_t p = config_str_len(buf);
        if (rem_sec >= 100u) {
            buf[p++] = (char)('0' + (rem_sec / 100u) % 10u);
        }
        if (rem_sec >= 10u) {
            buf[p++] = (char)('0' + (rem_sec / 10u) % 10u);
        }
        buf[p++] = (char)('0' + (rem_sec % 10u));
        buf[p] = '\0';
        config_str_copy(buf + p, (uint32_t)sizeof(buf) - p, " s");
        menu_print_centered(row0, buf, MENU_SCREEN_FG, MENU_SCREEN_BG);
        return;
    }

    if (e->type == BOOT_TYPE_REBOOT) {
        menu_print_centered(row0, "Reboot device into iOS", MENU_SCREEN_FG, MENU_SCREEN_BG);
    } else if (e->bootargs[0] != '\0') {
        menu_print_centered(row0, e->bootargs, MENU_SCREEN_FG, MENU_SCREEN_BG);
    } else {
        menu_print_centered(row0, e->kernel, MENU_SCREEN_FG, MENU_SCREEN_BG);
    }
}

static void menu_draw_hint(uint32_t row0, bool editor, const boot_entry_t *e)
{
    bool can_edit = editor && (e->type != BOOT_TYPE_REBOOT);
    menu_print_centered(row0,
                        can_edit ? "Vol+/Vol-: move   Power: boot   Hold Power: args"
                                 : "Vol+/Vol-: move   Power: boot",
                        MENU_SCREEN_FG,
                        MENU_SCREEN_BG);
}

static uint32_t menu_compute_box_w(const boot_entry_t *entries, uint32_t count)
{
    uint32_t w = 28u;
    for (uint32_t i = 0u; i < count; i++) {
        uint32_t tl = config_str_len(entries[i].title) + 6u;
        if (tl > w) {
            w = tl;
        }
    }
    uint32_t max_w = (MENU_COLS > 4u) ? (MENU_COLS - 4u) : MENU_COLS;
    if (w > max_w) {
        w = max_w;
    }
    return w;
}

static void menu_append_str(char *dst, uint32_t cap, const char *s)
{
    uint32_t cur = config_str_len(dst);
    config_str_copy(dst + cur, cap - cur, s);
}

static void menu_draw_bootargs_box(const char *bootargs)
{
    for (uint32_t r = 7u; r < 11u; r++) {
        menu_clear_line(r);
    }

    uint32_t blen = config_str_len(bootargs);
    if (blen == 0u) {
        menu_print_centered(8u, "<empty>", MENU_SCREEN_FG, MENU_SCREEN_BG);
        return;
    }

    uint32_t max_take = (MENU_COLS > 4u) ? (MENU_COLS - 4u) : MENU_COLS;
    if (max_take > 80u) {
        max_take = 80u;
    }
    if (max_take == 0u) {
        return;
    }

    char line[84];
    uint32_t off = 0u;
    uint32_t r = 7u;
    while (off < blen && r < 11u) {
        uint32_t take = blen - off;
        if (take > max_take) {
            take = max_take;
        }
        for (uint32_t k = 0u; k < take; k++) {
            line[k] = bootargs[off + k];
        }
        line[take] = '\0';
        menu_print_centered(r++, line, MENU_UNSEL_FG, MENU_UNSEL_BG);
        off += take;
    }
}

static void menu_draw_token(const char *tok, uint32_t row0, uint32_t col0, bool sel)
{
    menu_move(row0, col0);
    io_set_color(sel ? MENU_SEL_FG : MENU_UNSEL_FG, sel ? MENU_SEL_BG : MENU_UNSEL_BG);
    putc(' ');
    for (uint32_t k = 0u; tok[k] != '\0'; k++) {
        putc(tok[k]);
    }
    putc(' ');
}

static void menu_edit_bootargs(boot_entry_t *entry)
{
    static const struct {
        uint32_t count;
        const char *const tokens[14];
    } KB_ROWS[] = {
        {5u, {"[Done]", "[Cancel]", "[Backspace]", "[Clear]", "[Space]"}},
        {13u, {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m"}},
        {13u, {"n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z"}},
        {10u, {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}},
        {9u, {"-", "_", "=", ".", "/", ":", ",", "\"", "'"}},
    };
    constexpr uint32_t KB_ROW_COUNT = (uint32_t)(sizeof(KB_ROWS) / sizeof(KB_ROWS[0]));

    constexpr uint32_t MAX_TOKENS = 64u;
    const char *tok_text[MAX_TOKENS];
    uint32_t tok_row[MAX_TOKENS];
    uint32_t tok_col[MAX_TOKENS];
    uint32_t token_cnt = 0u;

    uint32_t footer_row = (MENU_ROWS > 3u) ? (MENU_ROWS - 3u) : 0u;
    uint32_t kb_top = 13u;
    uint32_t row_step = (kb_top + KB_ROW_COUNT * 2u <= footer_row) ? 2u : 1u;

    for (uint32_t r = 0u; r < KB_ROW_COUNT; r++) {
        uint32_t r_width = 0u;
        for (uint32_t c = 0u; c < KB_ROWS[r].count; c++) {
            r_width += config_str_len(KB_ROWS[r].tokens[c]) + 2u;
        }

        uint32_t c0 = (r_width < MENU_COLS) ? ((MENU_COLS - r_width) / 2u) : 0u;
        uint32_t r0 = kb_top + r * row_step;

        for (uint32_t c = 0u; c < KB_ROWS[r].count && token_cnt < MAX_TOKENS; c++) {
            tok_text[token_cnt] = KB_ROWS[r].tokens[c];
            tok_row[token_cnt] = r0;
            tok_col[token_cnt] = c0;
            c0 += config_str_len(KB_ROWS[r].tokens[c]) + 2u;
            token_cnt++;
        }
    }

    char backup[256];
    config_str_copy(backup, (uint32_t)sizeof(backup), entry->bootargs);

    uint32_t cur = 0u;
    uint32_t prev_cur = 0u;
    bool full_redraw = true;
    bool text_redraw = false;

    btn_wait_release(BTN_POWER);

    uint32_t up_ms = 0u;
    uint32_t dn_ms = 0u;

    for (;;) {
        if (full_redraw) {
            full_redraw = false;
            text_redraw = false;
            io_set_color(MENU_SCREEN_FG, MENU_SCREEN_BG);
            io_clear();

            menu_print_centered(3u, "Edit bootargs:", MENU_SCREEN_FG, MENU_SCREEN_BG);
            menu_print_centered(4u, entry->title, MENU_SCREEN_FG, MENU_SCREEN_BG);
            menu_draw_bootargs_box(entry->bootargs);

            for (uint32_t i = 0u; i < token_cnt; i++) {
                menu_draw_token(tok_text[i], tok_row[i], tok_col[i], i == cur);
            }
            prev_cur = cur;

            menu_print_centered(
                footer_row, "Vol+/Vol-: move   Power: select", MENU_SCREEN_FG, MENU_SCREEN_BG);
        } else {
            if (prev_cur != cur) {
                menu_draw_token(tok_text[prev_cur], tok_row[prev_cur], tok_col[prev_cur], false);
                menu_draw_token(tok_text[cur], tok_row[cur], tok_col[cur], true);
                prev_cur = cur;
            }
            if (text_redraw) {
                text_redraw = false;
                menu_draw_bootargs_box(entry->bootargs);
            }
        }

        io_delay_us(POLL_US);

        bool up = btn_pressed(BTN_VOL_UP);
        bool dn = btn_pressed(BTN_VOL_DOWN);

        if (up) {
            if (up_ms == 0u ||
                (up_ms >= REPEAT_DELAY_MS && ((up_ms - REPEAT_DELAY_MS) % REPEAT_RATE_MS) == 0u)) {
                cur = (cur == 0u) ? (token_cnt - 1u) : (cur - 1u);
            }
            up_ms++;
        } else {
            up_ms = 0u;
        }

        if (dn) {
            if (dn_ms == 0u ||
                (dn_ms >= REPEAT_DELAY_MS && ((dn_ms - REPEAT_DELAY_MS) % REPEAT_RATE_MS) == 0u)) {
                cur = (cur + 1u) % token_cnt;
            }
            dn_ms++;
        } else {
            dn_ms = 0u;
        }

        if (btn_pressed(BTN_POWER)) {
            btn_wait_release(BTN_POWER);

            if (cur == 0u) {
                // [Done]
                return;
            }
            if (cur == 1u) {
                // [Cancel]
                config_str_copy(entry->bootargs, (uint32_t)sizeof(entry->bootargs), backup);
                return;
            }
            if (cur == 2u) {
                // [Backspace]
                uint32_t l = config_str_len(entry->bootargs);
                if (l > 0u) {
                    entry->bootargs[l - 1u] = '\0';
                }
            } else if (cur == 3u) {
                // [Clear]
                entry->bootargs[0] = '\0';
            } else if (cur == 4u) {
                // [Space]
                uint32_t l = config_str_len(entry->bootargs);
                if (l > 0u && entry->bootargs[l - 1u] != ' ' &&
                    l + 1u < (uint32_t)sizeof(entry->bootargs)) {
                    menu_append_str(entry->bootargs, (uint32_t)sizeof(entry->bootargs), " ");
                }
            } else {
                menu_append_str(entry->bootargs, (uint32_t)sizeof(entry->bootargs), tok_text[cur]);
            }
            text_redraw = true;
        }
    }
}

uint32_t menu_run(const loader_cfg_t *cfg,
                  boot_entry_t *entries,
                  uint32_t count,
                  uint32_t default_idx,
                  bool allow_autoboot)
{
    if (count == 0u) {
        return 0u;
    }

    uint32_t selected = (default_idx < count) ? default_idx : 0u;
    bool autoboot = allow_autoboot && (cfg->timeout_sec > 0u) && !btn_pressed(BTN_VOL_UP) &&
                    !btn_pressed(BTN_VOL_DOWN);

    if (allow_autoboot && cfg->timeout_sec == 0u && !btn_pressed(BTN_VOL_UP) &&
        !btn_pressed(BTN_VOL_DOWN)) {
        return selected;
    }

    uint32_t box_w = menu_compute_box_w(entries, count);
    uint32_t box_col = (MENU_COLS - box_w) / 2u;
    uint32_t block_h = count + 6u;
    uint32_t top_row = (block_h < MENU_ROWS) ? ((MENU_ROWS - block_h) / 2u) : 1u;
    uint32_t list_row = top_row + 2u;
    uint32_t status_row = list_row + count + 1u;
    uint32_t hint_row = status_row + 2u;

    uint32_t rem_sec = cfg->timeout_sec;
    uint64_t deadline_ms = io_uptime_ms() + (uint64_t)cfg->timeout_sec * 1000ull;

    bool full_redraw = true;
    bool prev_up = btn_pressed(BTN_VOL_UP);
    bool prev_dn = btn_pressed(BTN_VOL_DOWN);

    for (;;) {
        if (full_redraw) {
            full_redraw = false;
            io_set_color(MENU_SCREEN_FG, MENU_SCREEN_BG);
            io_clear();

            menu_print_centered(top_row, "nuloader", MENU_SCREEN_FG, MENU_SCREEN_BG);
            for (uint32_t i = 0u; i < count; i++) {
                menu_draw_entry(list_row, box_col, box_w, i, &entries[i], i == selected);
            }
            menu_draw_status(status_row, autoboot, rem_sec, &entries[selected]);
            menu_draw_hint(hint_row, cfg->editor, &entries[selected]);
        }

        if (autoboot) {
            uint64_t now = io_uptime_ms();
            if (now >= deadline_ms) {
                return selected;
            }
            uint32_t new_rem = (uint32_t)((deadline_ms - now + 999ull) / 1000ull);
            if (new_rem != rem_sec) {
                rem_sec = new_rem;
                menu_draw_status(status_row, true, rem_sec, &entries[selected]);
            }
        }

        io_delay_us(POLL_US);

        bool up = btn_pressed(BTN_VOL_UP);
        bool dn = btn_pressed(BTN_VOL_DOWN);

        if (up && !prev_up) {
            autoboot = false;
            uint32_t old = selected;
            selected = (selected == 0u) ? (count - 1u) : (selected - 1u);
            menu_draw_entry(list_row, box_col, box_w, old, &entries[old], false);
            menu_draw_entry(list_row, box_col, box_w, selected, &entries[selected], true);
            menu_draw_status(status_row, false, 0u, &entries[selected]);
            menu_draw_hint(hint_row, cfg->editor, &entries[selected]);
        } else if (dn && !prev_dn) {
            autoboot = false;
            uint32_t old = selected;
            selected = (selected + 1u) % count;
            menu_draw_entry(list_row, box_col, box_w, old, &entries[old], false);
            menu_draw_entry(list_row, box_col, box_w, selected, &entries[selected], true);
            menu_draw_status(status_row, false, 0u, &entries[selected]);
            menu_draw_hint(hint_row, cfg->editor, &entries[selected]);
        }
        prev_up = up;
        prev_dn = dn;

        if (btn_pressed(BTN_POWER)) {
            if (autoboot) {
                autoboot = false;
                menu_draw_status(status_row, false, 0u, &entries[selected]);
            }
            uint32_t held_ms = 0u;
            while (btn_pressed(BTN_POWER) && held_ms < POWER_EDIT_MS) {
                io_delay_us(POLL_US);
                held_ms++;
            }
            if (held_ms >= POWER_EDIT_MS && cfg->editor &&
                entries[selected].type != BOOT_TYPE_REBOOT) {
                menu_edit_bootargs(&entries[selected]);
                prev_up = btn_pressed(BTN_VOL_UP);
                prev_dn = btn_pressed(BTN_VOL_DOWN);
                full_redraw = true;
            } else {
                btn_wait_release(BTN_POWER);
                return selected;
            }
        }
    }
}
