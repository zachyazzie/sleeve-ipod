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
#ifndef SLEEVE_GFX_H
#define SLEEVE_GFX_H

#include <stdint.h>
#include <stdbool.h>
#include "lcd.h"

#if LCD_PIXELFORMAT != RGB565
#error "apps/sleeve draws RGB565 only"
#endif

#define SCREEN_W LCD_WIDTH
#define SCREEN_H LCD_HEIGHT

typedef uint16_t px;

#define RGB(hex) ((px)(((((hex) >> 16) & 0xF8) << 8) | ((((hex) >> 8) & 0xFC) << 3) | (((hex) & 0xFF) >> 3)))

/* A drawing target with a clip rectangle; screens draw into their own canvases. */
struct canvas {
    px *buf;
    int w, h;
    int cx0, cy0, cx1, cy1;
};

void canvas_init(struct canvas *c, px *buf, int w, int h);
void canvas_clip(struct canvas *c, int x0, int y0, int x1, int y1);
void canvas_unclip(struct canvas *c);

static inline px px_blend(px d, px s, unsigned a)
{
    uint32_t dd, ss;
    a = (a * 32 + 128) >> 8;
    dd = (d | ((uint32_t)d << 16)) & 0x07E0F81F;
    ss = (s | ((uint32_t)s << 16)) & 0x07E0F81F;
    dd = (dd + (((ss - dd) * a) >> 5)) & 0x07E0F81F;
    return (px)(dd | (dd >> 16));
}

px px_mix(px a, px b, int t256);

void gfx_fill(struct canvas *c, int x, int y, int w, int h, px color);
void gfx_fill_alpha(struct canvas *c, int x, int y, int w, int h, px color, unsigned alpha);
void gfx_round_rect(struct canvas *c, int x, int y, int w, int h, int r, px color, unsigned alpha);
void gfx_vgradient(struct canvas *c, int x, int y, int w, int h, px top, px bottom);
void gfx_hline_alpha(struct canvas *c, int x, int y, int w, px color, unsigned alpha);
void gfx_alpha_mask(struct canvas *c, int x, int y, const unsigned char *mask, int mw, int mh, int stride, px color, unsigned alpha);
void gfx_blit(struct canvas *c, int x, int y, const px *src, int sw, int sh);
void gfx_blit_rounded(struct canvas *c, int x, int y, const px *src, int sw, int sh, int r);
void gfx_chevron(struct canvas *c, int x, int y, px color);

/* Icon paths are polylines in tenths of a 24x20 design box; ICON_BREAK starts a new line, ICON_END stops. */
#define ICON_BREAK (-1)
#define ICON_END (-2)
void gfx_icon(struct canvas *c, int x, int y, int w, const short *path, int stroke10, px color);

#endif
