#include <acm.h>
#include <glyph.h>
#include <hw_regs.h>
#include <io.h>
#include <menu.h>

#include <stdcountof.h>
#include <string.h>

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

static void menu_move(uint32_t row0, uint32_t col0) { io_set_cursor(row0, col0); }

static void menu_clear_line(uint32_t row0)
{
    io_set_color(MENU_SCREEN_FG, MENU_SCREEN_BG);
    io_clear_line(row0);
}

static inline void menu_putc_safe(char c)
{
    uint8_t u = (uint8_t)c;
    putc_raw((u < 0x20u || u >= 0x7fu) ? '?' : c);
}

static void menu_print_centered(uint32_t row0, const char *s, uint32_t fg, uint32_t bg)
{
    menu_clear_line(row0);
    uint32_t len = (s == nullptr) ? 0u : (uint32_t)strlen(s);
    if (len > MENU_COLS)
        len = MENU_COLS;
    menu_move(row0, (MENU_COLS - len) / 2u);
    io_set_color(fg, bg);
    for (uint32_t i = 0u; i < len; i++)
        menu_putc_safe(s[i]);
    io_flush();
}

static bool menu_entry_editable(const boot_entry_t *e)
{
    return e->type != BOOT_TYPE_REBOOT && e->type != BOOT_TYPE_DFU && e->type != BOOT_TYPE_RECOVERY;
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

    uint32_t inner = (box_w > 4u) ? (box_w - 4u) : 0u;
    uint32_t tlen = (uint32_t)strlen(e->title);
    if (tlen > inner)
        tlen = inner;

    putc_raw(' ');
    putc_raw(' ');
    for (uint32_t i = 0u; i < tlen; i++)
        menu_putc_safe(e->title[i]);
    for (uint32_t i = tlen; i < inner + 2u; i++)
        putc_raw(' ');
    io_flush();
}

static void menu_draw_status(uint32_t row0, bool autoboot, uint32_t rem_sec, const boot_entry_t *e)
{
    if (autoboot) {
        uint32_t t = rem_sec, d = 1u;
        while ((t /= 10u) != 0u)
            d++;
        uint32_t len = 10u + d;
        menu_clear_line(row0);
        menu_move(row0, (len < MENU_COLS) ? ((MENU_COLS - len) / 2u) : 0u);
        printf("Boot in %u s", rem_sec);
        return;
    }

    const char *msg = (e->type == BOOT_TYPE_RECOVERY) ? "Enter USB Recovery Mode"
                      : (e->type == BOOT_TYPE_DFU)    ? "Enter USB kDFU Mode"
                      : (e->type == BOOT_TYPE_REBOOT) ? "Reboot device into iOS"
                      : (e->bootargs[0] != '\0')      ? e->bootargs
                                                      : e->kernel;
    menu_print_centered(row0, msg, MENU_SCREEN_FG, MENU_SCREEN_BG);
}

static void menu_draw_hint(uint32_t row0, bool editor, const boot_entry_t *e)
{
    menu_print_centered(row0,
                        (editor && menu_entry_editable(e))
                            ? "Vol+/Vol-: move   Power: boot   Hold Power: args"
                            : "Vol+/Vol-: move   Power: boot",
                        MENU_SCREEN_FG,
                        MENU_SCREEN_BG);
}

static uint32_t menu_compute_box_w(const boot_entry_t *entries, uint32_t count)
{
    uint32_t w = 28u;
    for (uint32_t i = 0u; i < count; i++) {
        uint32_t tl = (uint32_t)strlen(entries[i].title) + 6u;
        if (tl > w)
            w = tl;
    }
    uint32_t max_w = (MENU_COLS > 4u) ? (MENU_COLS - 4u) : MENU_COLS;
    return (w > max_w) ? max_w : w;
}

static void menu_draw_bootargs_box(const char *bootargs)
{
    for (uint32_t r = 7u; r < 11u; r++)
        menu_clear_line(r);

    uint32_t blen = (bootargs == nullptr) ? 0u : (uint32_t)strlen(bootargs);
    if (blen == 0u) {
        menu_print_centered(8u, "<empty>", MENU_SCREEN_FG, MENU_SCREEN_BG);
        return;
    }

    uint32_t max_take = (MENU_COLS > 4u) ? (MENU_COLS - 4u) : MENU_COLS;
    if (max_take > 80u)
        max_take = 80u;
    if (max_take == 0u)
        return;

    char line[84];
    for (uint32_t off = 0u, r = 7u; off < blen && r < 11u;) {
        uint32_t take = blen - off;
        if (take > max_take)
            take = max_take;
        memcpy(line, bootargs + off, take);
        line[take] = '\0';
        menu_print_centered(r++, line, MENU_UNSEL_FG, MENU_UNSEL_BG);
        off += take;
    }
}

static void menu_draw_token(const char *tok, uint32_t row0, uint32_t col0, bool sel, bool upper)
{
    char buf[2];
    if (upper && tok[0] >= 'a' && tok[0] <= 'z' && tok[1] == '\0') {
        buf[0] = (char)(tok[0] - ('a' - 'A'));
        buf[1] = '\0';
        tok = buf;
    }
    menu_move(row0, col0);
    io_set_color(sel ? MENU_SEL_FG : MENU_UNSEL_FG, sel ? MENU_SEL_BG : MENU_UNSEL_BG);
    printf(" %s ", tok);
}

static bool key_step(bool pressed, uint32_t *held_ms)
{
    if (!pressed) {
        *held_ms = 0u;
        return false;
    }
    uint32_t m = (*held_ms)++;
    return m == 0u || (m >= REPEAT_DELAY_MS && ((m - REPEAT_DELAY_MS) % REPEAT_RATE_MS) == 0u);
}

static void menu_edit_bootargs(boot_entry_t *entry)
{
    static const char *const KB_ROWS[][14] = {
        {"[Done]", "[Cancel]", "[Backspace]", "[Clear]", "[Space]", "[Shift]"},
        {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m"},
        {"n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z"},
        {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"},
        {"-", "_", "=", ".", "/", ":", ",", "\"", "'"},
    };

    constexpr uint32_t MAX_TOKENS = 64u;
    const char *tok_text[MAX_TOKENS];
    uint32_t tok_row[MAX_TOKENS], tok_col[MAX_TOKENS], token_cnt = 0u;

    uint32_t footer_row = (MENU_ROWS > 3u) ? (MENU_ROWS - 3u) : 0u;
    uint32_t kb_top = 13u;
    uint32_t row_step = (kb_top + countof(KB_ROWS) * 2u <= footer_row) ? 2u : 1u;

    for (size_t r = 0u; r < countof(KB_ROWS); r++) {
        uint32_t r_width = 0u;
        for (size_t c = 0u; c < countof(KB_ROWS[r]) && KB_ROWS[r][c] != nullptr; c++)
            r_width += (uint32_t)strlen(KB_ROWS[r][c]) + 2u;

        uint32_t c0 = (r_width < MENU_COLS) ? ((MENU_COLS - r_width) / 2u) : 0u;
        uint32_t r0 = kb_top + (uint32_t)r * row_step;

        for (size_t c = 0u;
             c < countof(KB_ROWS[r]) && KB_ROWS[r][c] != nullptr && token_cnt < MAX_TOKENS;
             c++) {
            tok_text[token_cnt] = KB_ROWS[r][c];
            tok_row[token_cnt] = r0;
            tok_col[token_cnt] = c0;
            c0 += (uint32_t)strlen(KB_ROWS[r][c]) + 2u;
            token_cnt++;
        }
    }

    char backup[256];
    strlcpy(backup, entry->bootargs, (uint32_t)sizeof(backup));

    uint32_t cur = 0u, prev_cur = 0u, up_ms = 0u, dn_ms = 0u;
    bool full_redraw = true, text_redraw = false, shift = false;

    btn_wait_release(BTN_POWER);

    for (;;) {
        acm_poll();
        if (acm_take_menu_redraw()) {
            full_redraw = true;
            up_ms = dn_ms = 0u;
        }
        bool owned = acm_screen_owned();
        if (!owned) {
            if (full_redraw) {
                full_redraw = text_redraw = false;
                io_set_color(MENU_SCREEN_FG, MENU_SCREEN_BG);
                io_clear();
                menu_print_centered(3u, "Edit bootargs:", MENU_SCREEN_FG, MENU_SCREEN_BG);
                menu_print_centered(4u, entry->title, MENU_SCREEN_FG, MENU_SCREEN_BG);
                menu_draw_bootargs_box(entry->bootargs);
                for (uint32_t i = 0u; i < token_cnt; i++) {
                    const char *label = (i == 5u && shift) ? "[SHIFT]" : tok_text[i];
                    menu_draw_token(label, tok_row[i], tok_col[i], i == cur, shift);
                }
                prev_cur = cur;
                menu_print_centered(
                    footer_row, "Vol+/Vol-: move   Power: select", MENU_SCREEN_FG, MENU_SCREEN_BG);
            } else {
                if (prev_cur != cur) {
                    const char *prev_lbl =
                        (prev_cur == 5u && shift) ? "[SHIFT]" : tok_text[prev_cur];
                    const char *cur_lbl = (cur == 5u && shift) ? "[SHIFT]" : tok_text[cur];
                    menu_draw_token(prev_lbl, tok_row[prev_cur], tok_col[prev_cur], false, shift);
                    menu_draw_token(cur_lbl, tok_row[cur], tok_col[cur], true, shift);
                    prev_cur = cur;
                }
                if (text_redraw) {
                    text_redraw = false;
                    menu_draw_bootargs_box(entry->bootargs);
                }
            }
        }

        io_delay_us(POLL_US);

        if (owned) {
            if (btn_pressed(BTN_POWER)) {
                btn_wait_release(BTN_POWER);
                acm_close_screen();
                full_redraw = true;
                up_ms = dn_ms = 0u;
            }
            continue;
        }

        if (key_step(btn_pressed(BTN_VOL_UP), &up_ms))
            cur = (cur == 0u) ? (token_cnt - 1u) : (cur - 1u);
        if (key_step(btn_pressed(BTN_VOL_DOWN), &dn_ms))
            cur = (cur + 1u) % token_cnt;

        if (btn_pressed(BTN_POWER)) {
            btn_wait_release(BTN_POWER);
            if (cur == 0u)
                return;
            if (cur == 1u) {
                strlcpy(entry->bootargs, backup, (uint32_t)sizeof(entry->bootargs));
                return;
            }
            if (cur == 2u) {
                size_t l = strlen(entry->bootargs);
                if (l > 0u)
                    entry->bootargs[l - 1u] = '\0';
            } else if (cur == 3u) {
                entry->bootargs[0] = '\0';
            } else if (cur == 4u) {
                size_t l = strlen(entry->bootargs);
                if (l > 0u && entry->bootargs[l - 1u] != ' ' && l + 1u < sizeof(entry->bootargs))
                    strlcat(entry->bootargs, " ", (uint32_t)sizeof(entry->bootargs));
            } else if (cur == 5u) {
                shift = !shift;
                full_redraw = true;
            } else {
                const char *tok = tok_text[cur];
                char up[2];
                if (shift && tok[0] >= 'a' && tok[0] <= 'z' && tok[1] == '\0') {
                    up[0] = (char)(tok[0] - ('a' - 'A'));
                    up[1] = '\0';
                    tok = up;
                }
                strlcat(entry->bootargs, tok, (uint32_t)sizeof(entry->bootargs));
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
    if (cfg == nullptr || entries == nullptr || count == 0u)
        return 0u;

    uint32_t selected = (default_idx < count) ? default_idx : 0u;
    bool no_vol = !btn_pressed(BTN_VOL_UP) && !btn_pressed(BTN_VOL_DOWN);
    if (allow_autoboot && cfg->timeout_sec == 0u && no_vol)
        return selected;

    bool autoboot = allow_autoboot && (cfg->timeout_sec > 0u) && no_vol;
    uint32_t box_w = menu_compute_box_w(entries, count);
    uint32_t box_col = (MENU_COLS - box_w) / 2u;
    uint32_t block_h = count + 6u;
    uint32_t top_row = (block_h < MENU_ROWS) ? ((MENU_ROWS - block_h) / 2u) : 1u;
    uint32_t list_row = top_row + 2u, status_row = list_row + count + 1u,
             hint_row = status_row + 2u;

    uint32_t rem_sec = cfg->timeout_sec;
    uint64_t deadline_ms = io_uptime_ms() + (uint64_t)cfg->timeout_sec * 1000ull;
    bool full_redraw = true, skip_first_clear = allow_autoboot;
    bool prev_up = btn_pressed(BTN_VOL_UP), prev_dn = btn_pressed(BTN_VOL_DOWN);

    for (;;) {
        acm_poll();
        if (acm_take_cancel_autoboot() && autoboot) {
            autoboot = false;
            if (!acm_screen_owned())
                menu_draw_status(status_row, false, 0u, &entries[selected]);
        }
        if (acm_take_menu_redraw()) {
            autoboot = false;
            full_redraw = true;
            skip_first_clear = false;
            prev_up = btn_pressed(BTN_VOL_UP);
            prev_dn = btn_pressed(BTN_VOL_DOWN);
        }

        bool owned = acm_screen_owned();
        if (!owned && full_redraw) {
            full_redraw = false;
            io_set_color(MENU_SCREEN_FG, MENU_SCREEN_BG);
            if (skip_first_clear)
                skip_first_clear = false;
            else
                io_clear();
            menu_print_centered(top_row, "nuloader", MENU_SCREEN_FG, MENU_SCREEN_BG);
            for (uint32_t i = 0u; i < count; i++)
                menu_draw_entry(list_row, box_col, box_w, i, &entries[i], i == selected);
            menu_draw_status(status_row, autoboot, rem_sec, &entries[selected]);
            menu_draw_hint(hint_row, cfg->editor, &entries[selected]);
        }

        if (autoboot && !owned) {
            uint64_t now = io_uptime_ms();
            if (now >= deadline_ms)
                return selected;
            uint32_t new_rem = (uint32_t)((deadline_ms - now + 999ull) / 1000ull);
            if (new_rem != rem_sec) {
                rem_sec = new_rem;
                menu_draw_status(status_row, true, rem_sec, &entries[selected]);
            }
        }

        io_delay_us(POLL_US);

        if (owned) {
            if (btn_pressed(BTN_POWER)) {
                btn_wait_release(BTN_POWER);
                acm_close_screen();
                autoboot = false;
                full_redraw = true;
                skip_first_clear = false;
                prev_up = btn_pressed(BTN_VOL_UP);
                prev_dn = btn_pressed(BTN_VOL_DOWN);
            }
            continue;
        }

        bool up = btn_pressed(BTN_VOL_UP), dn = btn_pressed(BTN_VOL_DOWN);
        if ((up && !prev_up) || (dn && !prev_dn)) {
            autoboot = false;
            uint32_t old = selected;
            selected = (up && !prev_up) ? ((selected == 0u) ? (count - 1u) : (selected - 1u))
                                        : ((selected + 1u) % count);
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
            if (cfg->editor && menu_entry_editable(&entries[selected])) {
                uint32_t held_ms = 0u;
                while (btn_pressed(BTN_POWER) && held_ms < POWER_EDIT_MS) {
                    acm_poll();
                    io_delay_us(POLL_US);
                    held_ms++;
                }
                if (held_ms >= POWER_EDIT_MS) {
                    menu_edit_bootargs(&entries[selected]);
                    prev_up = btn_pressed(BTN_VOL_UP);
                    prev_dn = btn_pressed(BTN_VOL_DOWN);
                    full_redraw = true;
                    continue;
                }
            }
            btn_wait_release(BTN_POWER);
            return selected;
        }
    }
}
