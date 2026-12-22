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
#include <string.h>
#include "sleeve/gfx.h"

#define MAX_RADIUS 64
#define CORNER_SLOTS 4

struct corner_slot {
    int r;
    unsigned long used;
    unsigned char cov[MAX_RADIUS * MAX_RADIUS];
};
static struct corner_slot corners[CORNER_SLOTS];
static unsigned long corner_clock;

static const unsigned char *corner(int r)
{
    struct corner_slot *slot = &corners[0];
    int i, j, sx, sy, r8 = r * 8, rr = r8 * r8;
    for (i = 0; i < CORNER_SLOTS; i++) {
        if (corners[i].r == r) {
            corners[i].used = ++corner_clock;
            return corners[i].cov;
        }
        if (corners[i].used < slot->used)
            slot = &corners[i];
    }
    for (j = 0; j < r; j++) {
        for (i = 0; i < r; i++) {
            int hits = 0;
            for (sy = 0; sy < 4; sy++) {
                for (sx = 0; sx < 4; sx++) {
                    int dx = r8 - (i * 8 + sx * 2 + 1);
                    int dy = r8 - (j * 8 + sy * 2 + 1);
                    if (dx * dx + dy * dy <= rr)
                        hits++;
                }
            }
            slot->cov[j * r + i] = hits >= 16 ? 255 : hits * 16;
        }
    }
    slot->r = r;
    slot->used = ++corner_clock;
    return slot->cov;
}

void canvas_init(struct canvas *c, px *buf, int w, int h)
{
    c->buf = buf;
    c->w = w;
    c->h = h;
    canvas_unclip(c);
}

void canvas_clip(struct canvas *c, int x0, int y0, int x1, int y1)
{
    c->cx0 = x0 < 0 ? 0 : x0;
    c->cy0 = y0 < 0 ? 0 : y0;
    c->cx1 = x1 > c->w ? c->w : x1;
    c->cy1 = y1 > c->h ? c->h : y1;
}

void canvas_unclip(struct canvas *c)
{
    c->cx0 = 0;
    c->cy0 = 0;
    c->cx1 = c->w;
    c->cy1 = c->h;
}

px px_mix(px a, px b, int t256)
{
    if (t256 <= 0)
        return a;
    if (t256 >= 256)
        return b;
    return px_blend(a, b, t256 > 255 ? 255 : t256);
}

static inline void blend_at(struct canvas *c, int x, int y, px color, unsigned a)
{
    px *p;
    if (a == 0 || x < c->cx0 || x >= c->cx1 || y < c->cy0 || y >= c->cy1)
        return;
    p = &c->buf[y * c->w + x];
    *p = a >= 255 ? color : px_blend(*p, color, a);
}

void gfx_fill(struct canvas *c, int x, int y, int w, int h, px color)
{
    int x0 = x < c->cx0 ? c->cx0 : x, y0 = y < c->cy0 ? c->cy0 : y;
    int x1 = x + w > c->cx1 ? c->cx1 : x + w, y1 = y + h > c->cy1 ? c->cy1 : y + h;
    int i, j;
    for (j = y0; j < y1; j++) {
        px *row = &c->buf[j * c->w];
        for (i = x0; i < x1; i++)
            row[i] = color;
    }
}

void gfx_fill_alpha(struct canvas *c, int x, int y, int w, int h, px color, unsigned alpha)
{
    int x0 = x < c->cx0 ? c->cx0 : x, y0 = y < c->cy0 ? c->cy0 : y;
    int x1 = x + w > c->cx1 ? c->cx1 : x + w, y1 = y + h > c->cy1 ? c->cy1 : y + h;
    int i, j;
    if (alpha >= 255) {
        gfx_fill(c, x, y, w, h, color);
        return;
    }
    for (j = y0; j < y1; j++) {
        px *row = &c->buf[j * c->w];
        for (i = x0; i < x1; i++)
            row[i] = px_blend(row[i], color, alpha);
    }
}

void gfx_hline_alpha(struct canvas *c, int x, int y, int w, px color, unsigned alpha)
{
    gfx_fill_alpha(c, x, y, w, 1, color, alpha);
}

void gfx_round_rect(struct canvas *c, int x, int y, int w, int h, int r, px color, unsigned alpha)
{
    const unsigned char *cov;
    int j, i;
    if (r * 2 > h)
        r = h / 2;
    if (r * 2 > w)
        r = w / 2;
    if (r > MAX_RADIUS)
        r = MAX_RADIUS;
    if (r <= 0) {
        gfx_fill_alpha(c, x, y, w, h, color, alpha);
        return;
    }
    cov = corner(r);
    for (j = 0; j < h; j++) {
        int cj = j < r ? j : (j >= h - r ? h - 1 - j : -1);
        if (cj < 0) {
            gfx_fill_alpha(c, x, y + j, w, 1, color, alpha);
            continue;
        }
        for (i = 0; i < r; i++) {
            unsigned a = cov[cj * r + i] * alpha / 255;
            blend_at(c, x + i, y + j, color, a);
            blend_at(c, x + w - 1 - i, y + j, color, a);
        }
        gfx_fill_alpha(c, x + r, y + j, w - 2 * r, 1, color, alpha);
    }
}

void gfx_vgradient(struct canvas *c, int x, int y, int w, int h, px top, px bottom)
{
    int j;
    for (j = 0; j < h; j++)
        gfx_fill(c, x, y + j, w, 1, px_mix(top, bottom, h > 1 ? j * 256 / (h - 1) : 0));
}

void gfx_alpha_mask(struct canvas *c, int x, int y, const unsigned char *mask, int mw, int mh, int stride, px color, unsigned alpha)
{
    int i, j;
    for (j = 0; j < mh; j++) {
        int yy = y + j;
        if (yy < c->cy0 || yy >= c->cy1)
            continue;
        for (i = 0; i < mw; i++) {
            unsigned a = mask[j * stride + i];
            if (a)
                blend_at(c, x + i, yy, color, alpha >= 255 ? a : a * alpha / 255);
        }
    }
}

void gfx_blit(struct canvas *c, int x, int y, const px *src, int sw, int sh)
{
    int j, i0 = 0, n = sw;
    if (x < c->cx0) {
        i0 = c->cx0 - x;
        n -= i0;
    }
    if (x + sw > c->cx1)
        n -= x + sw - c->cx1;
    if (n <= 0)
        return;
    for (j = 0; j < sh; j++) {
        int yy = y + j;
        if (yy < c->cy0 || yy >= c->cy1)
            continue;
        memcpy(&c->buf[yy * c->w + x + i0], &src[j * sw + i0], n * sizeof(px));
    }
}

void gfx_blit_rounded(struct canvas *c, int x, int y, const px *src, int sw, int sh, int r)
{
    const unsigned char *cov;
    int i, j;
    if (r > MAX_RADIUS)
        r = MAX_RADIUS;
    if (r <= 0) {
        gfx_blit(c, x, y, src, sw, sh);
        return;
    }
    cov = corner(r);
    for (j = 0; j < sh; j++) {
        int cj = j < r ? j : (j >= sh - r ? sh - 1 - j : -1);
        const px *row = &src[j * sw];
        if (cj < 0) {
            gfx_blit(c, x, y + j, row, sw, 1);
            continue;
        }
        for (i = 0; i < sw; i++) {
            int ci = i < r ? i : (i >= sw - r ? sw - 1 - i : -1);
            blend_at(c, x + i, y + j, row[i], ci < 0 ? 255 : cov[cj * r + ci]);
        }
    }
}

static unsigned char chevron_mask[11 * 7];
static bool chevron_ready;

static int seg_cov(int px16, int py16, int ax, int ay, int bx, int by, int half16)
{
    long dx = bx - ax, dy = by - ay;
    long qx = px16 - ax, qy = py16 - ay;
    long len2 = dx * dx + dy * dy;
    long t = len2 ? (qx * dx + qy * dy) * 256 / len2 : 0;
    long ex, ey, d2;
    if (t < 0)
        t = 0;
    if (t > 256)
        t = 256;
    ex = ax + dx * t / 256 - px16;
    ey = ay + dy * t / 256 - py16;
    d2 = ex * ex + ey * ey;
    return d2 <= (long)half16 * half16;
}

void gfx_chevron(struct canvas *c, int x, int y, px color)
{
    if (!chevron_ready) {
        int i, j, sx, sy;
        for (j = 0; j < 11; j++) {
            for (i = 0; i < 7; i++) {
                int hits = 0;
                for (sy = 0; sy < 4; sy++) {
                    for (sx = 0; sx < 4; sx++) {
                        int qx = i * 16 + sx * 4 + 2, qy = j * 16 + sy * 4 + 2;
                        if (seg_cov(qx, qy, 24, 24, 88, 88, 14) || seg_cov(qx, qy, 88, 88, 24, 152, 14))
                            hits++;
                    }
                }
                chevron_mask[j * 7 + i] = hits >= 16 ? 255 : hits * 16;
            }
        }
        chevron_ready = true;
    }
    gfx_alpha_mask(c, x, y, chevron_mask, 7, 11, 7, color, 255);
}

#define ICON_SLOTS 8
#define ICON_MAX_W 32
#define ICON_MAX_H 27

struct icon_slot {
    const short *path;
    int w, stroke;
    unsigned long used;
    unsigned char mask[ICON_MAX_W * ICON_MAX_H];
};
static struct icon_slot icons[ICON_SLOTS];
static unsigned long icon_clock;

static const unsigned char *icon_mask(const short *path, int w, int h, int stroke10)
{
    struct icon_slot *slot = &icons[0];
    int i, j, sx, sy, k;
    long half = (long)stroke10 * 16 * w / 240 / 2;
    for (i = 0; i < ICON_SLOTS; i++) {
        if (icons[i].path == path && icons[i].w == w && icons[i].stroke == stroke10) {
            icons[i].used = ++icon_clock;
            return icons[i].mask;
        }
        if (icons[i].used < slot->used)
            slot = &icons[i];
    }
    for (j = 0; j < h; j++) {
        for (i = 0; i < w; i++) {
            int hits = 0;
            for (sy = 0; sy < 4; sy++) {
                for (sx = 0; sx < 4; sx++) {
                    int qx = i * 16 + sx * 4 + 2, qy = j * 16 + sy * 4 + 2;
                    bool in = false, have = false;
                    int px0 = 0, py0 = 0;
                    for (k = 0; path[k] != ICON_END && !in;) {
                        int ax, ay;
                        if (path[k] == ICON_BREAK) {
                            have = false;
                            k++;
                            continue;
                        }
                        ax = path[k] * 16 * w / 240;
                        ay = path[k + 1] * 16 * w / 240;
                        k += 2;
                        if (have)
                            in = seg_cov(qx, qy, px0, py0, ax, ay, (int)half);
                        px0 = ax;
                        py0 = ay;
                        have = true;
                    }
                    if (in)
                        hits++;
                }
            }
            slot->mask[j * w + i] = hits >= 16 ? 255 : hits * 16;
        }
    }
    slot->path = path;
    slot->w = w;
    slot->stroke = stroke10;
    slot->used = ++icon_clock;
    return slot->mask;
}

void gfx_icon(struct canvas *c, int x, int y, int w, const short *path, int stroke10, px color)
{
    int h = w * 20 / 24;
    if (w > ICON_MAX_W)
        return;
    gfx_alpha_mask(c, x, y, icon_mask(path, w, h, stroke10), w, h, w, color, 255);
}
