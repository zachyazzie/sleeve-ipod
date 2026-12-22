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
#ifndef SLEEVE_FONT_H
#define SLEEVE_FONT_H

#include "sleeve/gfx.h"

struct sleeve_glyph {
    unsigned int offset;
    unsigned char w, h;
    signed char left, top;
    unsigned short adv16;
};

struct sleeve_font {
    const unsigned char *bits;
    const struct sleeve_glyph *glyphs;
    int ascent, descent;
};

extern const struct sleeve_font font_title, font_menu, font_row, font_sub, font_small, font_head, font_np, font_letter;

int font_width(const struct sleeve_font *f, const char *s);
/* Draws s with its baseline at y; cuts it with an ellipsis past max_w (0 = no limit). Returns the pen x. */
int font_draw(struct canvas *c, const struct sleeve_font *f, int x, int y, const char *s, px color, int max_w);
/* Word-wraps s into at most max_lines lines of line_h; the last one is cut with an ellipsis. Returns the lines used. */
int font_draw_wrapped(struct canvas *c, const struct sleeve_font *f, int x, int y, const char *s, px color, int max_w, int line_h, int max_lines);
void font_draw_centered(struct canvas *c, const struct sleeve_font *f, int cx, int y, const char *s, px color, int max_w);

#endif
