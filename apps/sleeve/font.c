/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/
#include "sleeve/font.h"
#include "sleeve/fonts.h"

#define EXTRA_FIRST 95

static unsigned next_cp(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned cp;
    if (p[0] < 0x80) {
        cp = p[0];
        *s += 1;
    } else if ((p[0] & 0xE0) == 0xC0 && p[1]) {
        cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        *s += 2;
    } else if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) {
        cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        *s += 3;
    } else {
        cp = '?';
        *s += 1;
    }
    return cp;
}

static int glyph_index(unsigned cp)
{
    int i;
    if (cp >= 32 && cp <= 126)
        return cp - 32;
    for (i = EXTRA_FIRST; i < SLEEVE_FONT_CODEPOINTS; i++)
        if (sleeve_font_codepoints[i] == cp)
            return i;
    return '?' - 32;
}

int font_width(const struct sleeve_font *f, const char *s)
{
    int w16 = 0;
    while (*s)
        w16 += f->glyphs[glyph_index(next_cp(&s))].adv16;
    return (w16 + 15) / 16;
}

static int draw_run(struct canvas *c, const struct sleeve_font *f, int x16, int y, const char *s, const char *end, px color)
{
    while (*s && s != end) {
        const struct sleeve_glyph *g = &f->glyphs[glyph_index(next_cp(&s))];
        if (g->w)
            gfx_alpha_mask(c, (x16 + 8) / 16 + g->left, y - g->top, f->bits + g->offset, g->w, g->h, g->w, color, 255);
        x16 += g->adv16;
    }
    return x16;
}

int font_draw(struct canvas *c, const struct sleeve_font *f, int x, int y, const char *s, px color, int max_w)
{
    int x16 = x * 16;
    if (max_w > 0 && font_width(f, s) > max_w) {
        static const char ellipsis[] = "\xE2\x80\xA6";
        int limit16 = (max_w - font_width(f, ellipsis)) * 16, used = 0;
        const char *p = s, *cut = s;
        while (*p) {
            const char *q = p;
            int adv = f->glyphs[glyph_index(next_cp(&q))].adv16;
            if (used + adv > limit16)
                break;
            used += adv;
            p = q;
            if (*q != ' ')
                cut = q;
        }
        x16 = draw_run(c, f, x16, y, s, cut, color);
        x16 = draw_run(c, f, x16, y, ellipsis, 0, color);
        return (x16 + 15) / 16;
    }
    return (draw_run(c, f, x16, y, s, 0, color) + 15) / 16;
}

void font_draw_centered(struct canvas *c, const struct sleeve_font *f, int cx, int y, const char *s, px color, int max_w)
{
    int w = font_width(f, s);
    if (max_w > 0 && w > max_w)
        w = max_w;
    font_draw(c, f, cx - w / 2, y, s, color, max_w);
}
