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
#include "config.h"
#include "kernel.h"
#include "button.h"
#include "lcd.h"
#include "powermgmt.h"
#include "misc.h"
#include "sleeve/sleeve.h"
#include "sleeve/gfx.h"
#include "sleeve/font.h"

#define C_BG     RGB(0x0F1013)
#define C_GREY   RGB(0xA6AAB2)
#define C_TERT   RGB(0x6D7179)
#define C_WHITE  RGB(0xFFFFFF)
#define C_ACCENT RGB(0x3B82F6)

#define BAR_H 22
#define MENU_ROW_H 23
#define MENU_TOP 25
#define MENU_W 170
#define LIST_TOP 26
#define LIST_ROW_H 40
#define THUMB 32
#define TILE 120
#define MOSAIC 58

#define PILL_TICKS 12
#define SCROLL_TICKS 17
#define SLIDE_TICKS 26
#define MAX_DEPTH 8

struct album {
    const char *title, *artist;
    uint32_t c0, c1, tint;
    px thumb[THUMB * THUMB];
    px mosaic[MOSAIC * MOSAIC];
};

static struct album albums[] = {
    { "The Black Parade", "My Chemical Romance", 0xA3A7B0, 0x1E2026, 0x555963, {0}, {0} },
    { "Demon Days", "Gorillaz", 0x8AA04E, 0x1F2610, 0x506029, {0}, {0} },
    { "Dizzy Up the Girl", "Goo Goo Dolls", 0xD98A45, 0x5A2C12, 0x8E4F22, {0}, {0} },
    { "Dookie", "Green Day", 0x5B9BD5, 0x1B3A5C, 0x2F5E8F, {0}, {0} },
    { "Ill Communication", "Beastie Boys", 0xD4AE3A, 0x5C4708, 0x8F7316, {0}, {0} },
    { "Loveless", "My Bloody Valentine", 0xEE5A8C, 0x6B1238, 0x9C2452, {0}, {0} },
};
#define N_ALBUMS ((int)(sizeof(albums) / sizeof(albums[0])))

struct menu_item {
    const char *title, *sub;
    uint32_t c0, c1, tint;
    bool mosaic, round;
    px tile[TILE * TILE];
};

static struct menu_item menu[] = {
    { "Mixes", "New Music Weekly", 0x5C9BFF, 0x1D2F6B, 0x2B4C9B, false, false, {0} },
    { "Albums", "6 albums", 0, 0, 0x2F5E8F, true, false, {0} },
    { "Artists", "6 artists", 0x5B9BD5, 0x1B3A5C, 0x2F5E8F, false, true, {0} },
    { "Songs", "71 songs", 0, 0, 0x9C2452, true, false, {0} },
    { "Playlists", "3 playlists", 0x3C8DB0, 0x0E2A38, 0x2E6F8E, false, false, {0} },
    { "Your Year", "18,420 minutes", 0x7B5FD0, 0x3A1F33, 0x5B4B8A, false, false, {0} },
    { "Shuffle Songs", "71 songs", 0x5E97F8, 0x20477F, 0x26508F, false, false, {0} },
    { "Settings", "Accent: Blue", 0x4A4E56, 0x24272C, 0x363A41, false, false, {0} },
    { "Now Playing", "Basket Case", 0x5B9BD5, 0x1B3A5C, 0x2F5E8F, false, false, {0} },
};
#define N_MENU ((int)(sizeof(menu) / sizeof(menu[0])))

struct anim {
    int from, to;
    long t0;
    int ticks;
};

enum { SCR_MENU, SCR_LIST };

struct view {
    int kind;
    const char *title;
    int sel, count;
    int scroll;
    struct anim pill, scroller;
};

static struct view stack[MAX_DEPTH];
static int depth;
static int visible;
static struct anim strip;

static px frame_buf[SCREEN_W * SCREEN_H];
static struct canvas frame;

static int ease_out(int t1024)
{
    int u = 1024 - t1024;
    return 1024 - (int)((long)u * u / 1024 * u / 1024);
}

static int anim_value(const struct anim *a, long now, bool *running)
{
    long dt = now - a->t0;
    if (dt >= a->ticks || a->ticks <= 0)
        return a->to;
    *running = true;
    return a->from + (int)((long)(a->to - a->from) * ease_out((int)(dt * 1024 / a->ticks)) / 1024);
}

static void anim_to(struct anim *a, int to, int ticks, long now)
{
    bool dummy = false;
    a->from = anim_value(a, now, &dummy);
    a->to = to;
    a->t0 = now;
    a->ticks = ticks;
}

static void anim_set(struct anim *a, int v)
{
    a->from = a->to = v;
    a->t0 = 0;
    a->ticks = 0;
}

static void make_art(px *dst, int size, uint32_t c0, uint32_t c1)
{
    px a = RGB(c0), b = RGB(c1), white = C_WHITE;
    int x, y, cx = size * 28 / 100, cy = size * 22 / 100;
    long r2 = (long)(size * 44 / 100) * (size * 44 / 100);
    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            px p = px_mix(a, b, (x + y) * 256 / (2 * size - 2));
            long d2 = (long)(x - cx) * (x - cx) + (long)(y - cy) * (y - cy);
            if (d2 < r2)
                p = px_blend(p, white, (unsigned)(77 * (r2 - d2) / r2));
            dst[y * size + x] = p;
        }
    }
}

static void build_art(void)
{
    int i;
    for (i = 0; i < N_ALBUMS; i++) {
        make_art(albums[i].thumb, THUMB, albums[i].c0, albums[i].c1);
        make_art(albums[i].mosaic, MOSAIC, albums[i].c0, albums[i].c1);
    }
    for (i = 0; i < N_MENU; i++)
        if (!menu[i].mosaic)
            make_art(menu[i].tile, TILE, menu[i].c0, menu[i].c1);
}

static void pane_background(struct canvas *c, int x, int w, px tint)
{
    gfx_vgradient(c, x, 0, w, SCREEN_H / 2, tint, px_mix(C_BG, tint, 90));
    gfx_vgradient(c, x, SCREEN_H / 2, w, SCREEN_H - SCREEN_H / 2, px_mix(C_BG, tint, 90), C_BG);
}

static void draw_menu(struct canvas *c, struct view *s, int xo, long now, bool *running)
{
    struct menu_item *m = &menu[s->sel];
    int i, py = anim_value(&s->pill, now, running);
    int rx = xo + MENU_W, cx = rx + (SCREEN_W - MENU_W) / 2;

    gfx_fill(c, xo, 0, MENU_W, SCREEN_H, C_BG);
    gfx_round_rect(c, xo + 5, py / 16, MENU_W - 10, MENU_ROW_H - 2, 7, C_ACCENT, 255);
    for (i = 0; i < N_MENU; i++) {
        int y = MENU_TOP + i * MENU_ROW_H;
        font_draw(c, &font_menu, xo + 14, y + 16, menu[i].title, C_WHITE, MENU_W - 40);
        gfx_chevron(c, xo + MENU_W - 20, y + 6, i == s->sel ? C_WHITE : C_TERT);
    }

    pane_background(c, rx, SCREEN_W - MENU_W, RGB(m->tint));
    gfx_fill_alpha(c, rx, 0, 1, SCREEN_H, C_WHITE, 13);
    if (m->mosaic) {
        int first = s->sel == 3 ? 2 : 0;
        for (i = 0; i < 4; i++)
            gfx_blit_rounded(c, rx + 15 + (i % 2) * (MOSAIC + 4), 34 + (i / 2) * (MOSAIC + 4),
                             albums[first + i].mosaic, MOSAIC, MOSAIC, 6);
    } else {
        gfx_round_rect(c, rx + 15, 38, TILE, TILE, 12, RGB(0x000000), 70);
        gfx_blit_rounded(c, rx + 15, 34, m->tile, TILE, TILE, m->round ? TILE / 2 : 10);
    }
    font_draw_centered(c, &font_title, cx, 176, m->title, C_WHITE, 134);
    font_draw_centered(c, &font_sub, cx, 192, m->sub, C_GREY, 134);
}

static void draw_list(struct canvas *c, struct view *s, int xo, long now, bool *running)
{
    int i, scroll = anim_value(&s->scroller, now, running) / 16;
    int py = anim_value(&s->pill, now, running) / 16 - scroll;

    gfx_fill(c, xo, 0, SCREEN_W, SCREEN_H, C_BG);
    gfx_round_rect(c, xo + 5, py, SCREEN_W - 10, LIST_ROW_H - 2, 8, C_ACCENT, 255);
    for (i = 0; i < s->count; i++) {
        const struct album *a = &albums[i % N_ALBUMS];
        int y = LIST_TOP + i * LIST_ROW_H - scroll;
        bool on = i == s->sel;
        if (y > SCREEN_H || y + LIST_ROW_H < 0)
            continue;
        gfx_blit_rounded(c, xo + 11, y + 4, a->thumb, THUMB, THUMB, 5);
        font_draw(c, &font_row, xo + 52, y + 18, a->title, C_WHITE, 236);
        font_draw(c, &font_sub, xo + 52, y + 33, a->artist, on ? RGB(0xD5E3FD) : C_GREY, 236);
        gfx_chevron(c, xo + SCREEN_W - 20, y + 15, on ? C_WHITE : C_TERT);
    }
}

static void draw_bar(struct canvas *c, const char *title)
{
    int level = battery_level();
    int bx = SCREEN_W - 28;
    gfx_fill_alpha(c, 0, 0, SCREEN_W, BAR_H, C_BG, 220);
    font_draw(c, &font_title, 11, 15, title, C_WHITE, SCREEN_W - 60);
    if (level < 0)
        level = 100;
    gfx_round_rect(c, bx, 6, 18, 10, 3, RGB(0xFFFFFF), 140);
    gfx_round_rect(c, bx + 1, 7, 16, 8, 2, C_BG, 255);
    gfx_round_rect(c, bx + 2, 8, 2 + 12 * level / 100, 6, 1, C_WHITE, 255);
    gfx_fill_alpha(c, bx + 18, 9, 2, 4, C_WHITE, 140);
}

static bool render(long now)
{
    bool running = false;
    int i, pos = anim_value(&strip, now, &running);
    for (i = 0; i < visible; i++) {
        int xo = i * SCREEN_W - pos / 16;
        if (xo <= -SCREEN_W || xo >= SCREEN_W)
            continue;
        canvas_clip(&frame, xo, 0, xo + SCREEN_W, SCREEN_H);
        if (stack[i].kind == SCR_MENU)
            draw_menu(&frame, &stack[i], xo, now, &running);
        else
            draw_list(&frame, &stack[i], xo, now, &running);
    }
    canvas_unclip(&frame);
    draw_bar(&frame, depth == 1 ? "Sleeve" : stack[depth - 1].title);
    if (!running)
        visible = depth;
    return running;
}

static int row_y(const struct view *s, int i)
{
    return s->kind == SCR_MENU ? MENU_TOP + i * MENU_ROW_H : LIST_TOP + i * LIST_ROW_H;
}

static int row_h(const struct view *s)
{
    return s->kind == SCR_MENU ? MENU_ROW_H : LIST_ROW_H;
}

static void step(int d, long now)
{
    struct view *s = &stack[depth - 1];
    int sel = s->sel + d, y, h, scroll = s->scroll;
    if (sel < 0)
        sel = 0;
    if (sel >= s->count)
        sel = s->count - 1;
    if (sel == s->sel)
        return;
    s->sel = sel;
    y = row_y(s, sel);
    h = row_h(s);
    if (y - scroll < LIST_TOP + 2)
        scroll = y - (LIST_TOP + 2);
    if (y + h - scroll > SCREEN_H - 4)
        scroll = y + h - (SCREEN_H - 4);
    if (scroll < 0)
        scroll = 0;
    if (s->kind == SCR_MENU)
        scroll = 0;
    anim_to(&s->pill, (y + 1) * 16, PILL_TICKS, now);
    if (scroll != s->scroll) {
        s->scroll = scroll;
        anim_to(&s->scroller, scroll * 16, SCROLL_TICKS, now);
    }
}

static void push_list(const char *title, long now)
{
    struct view *s;
    if (depth >= MAX_DEPTH)
        return;
    s = &stack[depth++];
    memset(s, 0, sizeof(*s));
    s->kind = SCR_LIST;
    s->title = title;
    s->count = N_ALBUMS;
    anim_set(&s->pill, (LIST_TOP + 1) * 16);
    anim_set(&s->scroller, 0);
    visible = depth;
    anim_to(&strip, (depth - 1) * SCREEN_W * 16, SLIDE_TICKS, now);
}

static void pop(long now)
{
    if (depth <= 1)
        return;
    depth--;
    anim_to(&strip, (depth - 1) * SCREEN_W * 16, SLIDE_TICKS, now);
}

static void select_item(long now)
{
    struct view *s = &stack[depth - 1];
    if (s->kind == SCR_MENU)
        push_list(menu[s->sel].title, now);
}

static void handle(long btn, long now)
{
    if (btn & SYS_EVENT) {
        default_event_handler(btn);
        return;
    }
    if (btn & BUTTON_REL)
        return;
    if (btn & BUTTON_SCROLL_FWD) {
        step(1, now);
        return;
    }
    if (btn & BUTTON_SCROLL_BACK) {
        step(-1, now);
        return;
    }
    if (btn & BUTTON_REPEAT)
        return;
    if (btn & BUTTON_SELECT)
        select_item(now);
    else if (btn & BUTTON_MENU)
        pop(now);
}

#ifdef SIMULATOR
#include <stdlib.h>
#include <stdio.h>
#include "file.h"
#include "dir.h"

/* SLEEVE_SCRIPT drives the simulator: u d (scroll), s (select), m (menu), w<ticks>, shot:<name> to simdisk/sleeve-shots, q (quit). */
static const char *script;
static long script_wait_until;

static void save_shot(const char *name)
{
    static unsigned char row[SCREEN_W * 3];
    unsigned char hdr[54] = { 'B', 'M' };
    char path[96];
    int fd, x, y;
    uint32_t size = 54 + sizeof(row) * SCREEN_H;
    hdr[2] = size; hdr[3] = size >> 8; hdr[4] = size >> 16;
    hdr[10] = 54; hdr[14] = 40;
    hdr[18] = SCREEN_W & 0xFF; hdr[19] = SCREEN_W >> 8;
    hdr[22] = SCREEN_H & 0xFF; hdr[23] = SCREEN_H >> 8;
    hdr[26] = 1; hdr[28] = 24;
    mkdir("/sleeve-shots");
    snprintf(path, sizeof(path), "/sleeve-shots/%s.bmp", name);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    write(fd, hdr, sizeof(hdr));
    for (y = SCREEN_H - 1; y >= 0; y--) {
        for (x = 0; x < SCREEN_W; x++) {
            px p = frame_buf[y * SCREEN_W + x];
            row[x * 3 + 2] = ((p >> 11) & 0x1F) * 255 / 31;
            row[x * 3 + 1] = ((p >> 5) & 0x3F) * 255 / 63;
            row[x * 3 + 0] = (p & 0x1F) * 255 / 31;
        }
        write(fd, row, sizeof(row));
    }
    close(fd);
}

static long script_next(void)
{
    char tok[48];
    int n = 0;
    if (!script || TIME_BEFORE(current_tick, script_wait_until))
        return BUTTON_NONE;
    while (*script == ' ')
        script++;
    if (!*script) {
        script = NULL;
        return BUTTON_NONE;
    }
    while (*script && *script != ' ' && n < (int)sizeof(tok) - 1)
        tok[n++] = *script++;
    tok[n] = 0;
    if (!strcmp(tok, "u")) return BUTTON_SCROLL_BACK;
    if (!strcmp(tok, "d")) return BUTTON_SCROLL_FWD;
    if (!strcmp(tok, "s")) return BUTTON_SELECT;
    if (!strcmp(tok, "m")) return BUTTON_MENU;
    if (!strcmp(tok, "q")) exit(0);
    if (tok[0] == 'w')
        script_wait_until = current_tick + atoi(tok + 1);
    else if (!strncmp(tok, "shot:", 5))
        save_shot(tok + 5);
    return BUTTON_NONE;
}
#endif

void sleeve_main(void)
{
    struct view *root = &stack[0];
    canvas_init(&frame, frame_buf, SCREEN_W, SCREEN_H);
    build_art();
    memset(root, 0, sizeof(*root));
    root->kind = SCR_MENU;
    root->title = "Sleeve";
    root->count = N_MENU;
    anim_set(&root->pill, (MENU_TOP + 1) * 16);
    anim_set(&root->scroller, 0);
    depth = visible = 1;
    anim_set(&strip, 0);
    lcd_set_viewport(NULL);
#ifdef SIMULATOR
    script = getenv("SLEEVE_SCRIPT");
#endif

    for (;;) {
        long now = current_tick;
        bool busy = render(now);
        long btn;
        lcd_bitmap(frame_buf, 0, 0, SCREEN_W, SCREEN_H);
        lcd_update();
#ifdef SIMULATOR
        if (script) {
            btn = script_next();
            if (btn == BUTTON_NONE)
                btn = button_get_w_tmo(1);
        } else
#endif
        btn = button_get_w_tmo(busy ? 1 : HZ);
        if (btn != BUTTON_NONE)
            handle(btn, current_tick);
    }
}
