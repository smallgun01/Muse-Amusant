/* Host regression for the StickS3 caption font chain and real text pager. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "muse_chat_priv.h"
#include "muse_state.h"

LV_FONT_DECLARE(muse_font_cjk_tc_16);
LV_FONT_DECLARE(lv_font_unscii_16);

static lv_font_t caption_font;

void muse_state_page(const char *text, int *cols, int *lines)
{
    (void)text;
    *cols = 16;
    *lines = 2;
}

uint32_t lv_draw_buf_width_to_stride(uint32_t width, lv_color_format_t format)
{
    (void)format;
    return width;
}

void lv_draw_buf_flush_cache(const lv_draw_buf_t *buffer, const lv_area_t *area)
{
    (void)buffer;
    (void)area;
}

static int glyph_width(uint32_t letter, uint32_t next)
{
    return lv_font_get_glyph_width(&caption_font, letter, next);
}

static bool lookup(uint32_t cp, const lv_font_t *expected, bool placeholder)
{
    lv_font_glyph_dsc_t desc;
    bool found = lv_font_get_glyph_dsc(&caption_font, &desc, cp, 0);
    if (placeholder) return desc.is_placeholder;
    return found && !desc.is_placeholder && desc.resolved_font == expected;
}

static bool valid_utf8(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t n = *p < 0x80 ? 1 : (*p & 0xE0) == 0xC0 ? 2 :
                   (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 ? 4 : 0;
        if (!n) return false;
        for (size_t i = 1; i < n; i++) {
            if (!p[i] || (p[i] & 0xC0) != 0x80) return false;
        }
        p += n;
    }
    return true;
}

static bool starts_with_closing_punctuation(const char *line)
{
    static const char *const punctuation[] = {"，", "。", "、", "！", "？", "」", "』", "）", "】"};
    for (size_t i = 0; i < sizeof(punctuation) / sizeof(punctuation[0]); i++) {
        if (strncmp(line, punctuation[i], strlen(punctuation[i])) == 0) return true;
    }
    return false;
}

int main(void)
{
    caption_font = lv_font_unscii_16;
    caption_font.fallback = &muse_font_cjk_tc_16;

    if (!lookup('A', &caption_font, false)) return 1;
    if (!lookup(0x9F98, &muse_font_cjk_tc_16, false)) return 2; /* 龘 */
    if (!lookup(0x81FA, &muse_font_cjk_tc_16, false)) return 3; /* 臺 */
    if (!lookup(0xFF0C, &muse_font_cjk_tc_16, false)) return 4; /* ， */
    if (!lookup(0x3105, &muse_font_cjk_tc_16, false)) return 5; /* ㄅ */
    if (!lookup(0x3400, NULL, true)) return 6;                 /* CJK Extension A */
    if (!lookup(0x3042, NULL, true)) return 7;                 /* kana excluded */
    if (!lookup(0xD55C, NULL, true)) return 8;                 /* Hangul excluded */

    muse_chat_set_caption_px(64, glyph_width);
    const char *cjk = "繁體中文，字幕顯示正常。下一頁也完整。";
    char page[96];
    if (!muse_hatch_caption_at(cjk, 0, page, sizeof(page)) || !page[0] || !valid_utf8(page)) return 9;
    for (char *line = page; *line;) {
        if (starts_with_closing_punctuation(line)) return 10;
        char *newline = strchr(line, '\n');
        if (!newline) break;
        line = newline + 1;
    }
    if (!muse_hatch_caption_at(cjk, strlen(cjk) - 1, page, sizeof(page)) || !page[0] || !valid_utf8(page)) return 11;

    const char *mixed = "OK，繁體字幕 Mixed ASCII 123。";
    if (!muse_hatch_caption_at(mixed, 0, page, sizeof(page)) || !valid_utf8(page)) return 12;
    char small[20] = {0};
    (void)muse_hatch_caption_at(cjk, 0, small, sizeof(small));
    if (!small[0] || !valid_utf8(small) || strlen(small) >= sizeof(small) || strchr(small, '\n')) return 13;

    puts("PASS: LVGL glyph lookup/fallback, missing-glyph placeholder, Muse caption paging and buffer clipping");
    return 0;
}

