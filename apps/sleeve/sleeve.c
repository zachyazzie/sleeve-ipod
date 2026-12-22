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
#include <stdio.h>
#include "config.h"
#include "kernel.h"
#include "button.h"
#include "lcd.h"
#include "powermgmt.h"
#include "misc.h"
#include "settings.h"
#include "sound.h"
#include "sleeve/sleeve.h"
#include "sleeve/gfx.h"
#include "sleeve/font.h"
#include "sleeve/library.h"
#include "sleeve/player.h"

#define C_BG     RGB(0x0F1013)
#define C_GREY   RGB(0xA6AAB2)
#define C_TERT   RGB(0x6D7179)
#define C_WHITE  RGB(0xFFFFFF)
#define C_BLACK  RGB(0x000000)
#define C_ACCENT RGB(0x3B82F6)
#define C_ONSUB  RGB(0xD5E3FD)

#define BAR_H 22
#define MENU_ROW_H 23
#define MENU_TOP 25
#define MENU_W 170
#define LIST_TOP 26
#define LIST_ROW_H 40
#define TRACK_ROW_H 26
#define TRACKS_TOP 152
#define PILLS_Y 118

#define PILL_TICKS 12
#define SCROLL_TICKS 17
#define SLIDE_TICKS 26
#define LETTER_TICKS 70
#define VOLUME_TICKS 140
#define MAX_DEPTH 8
#define MAX_ITEMS 1024
#define MAX_SONGS 8192

struct anim {
    int from, to;
    long t0;
    int ticks;
};

enum { V_MENU, V_PLAYLISTS, V_ALBUMS, V_ARTISTS, V_SONGS, V_ALBUM, V_PLAYLIST, V_NOW };
enum { M_PLAYLISTS, M_ARTISTS, M_ALBUMS, M_SONGS, M_SHUFFLE, M_NOW };

static const char *const menu_titles[] = { "Playlists", "Artists", "Albums", "Songs", "Shuffle Songs", "Now Playing" };

struct view {
    int kind, arg;
    int sel, count, scroll;
    struct anim pill, scroller;
    int items[MAX_ITEMS];
};

static struct view stack[MAX_DEPTH];
static int depth, visible;
static struct anim strip;
static px frame_buf[SCREEN_W * SCREEN_H];
static struct canvas frame;
static int song_tmp[MAX_SONGS];

static int streak;
static long last_step, letter_until, volume_until;
static char letter[2];

static bool np_opts;
static int opt_sel;
static long opts_until;
#define OPTS_TICKS 500

static px np_bg[SCREEN_W * SCREEN_H];
static int np_bg_album = -1;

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

static int menu_count(void)
{
    return player_active() ? M_NOW + 1 : M_NOW;
}

static px tint_of(int album)
{
    return lib_album(album)->tint;
}

static const char *fmt_time(char *buf, long secs)
{
    if (secs < 0)
        secs = 0;
    if (secs > 359999)
        secs = 359999;
    snprintf(buf, 12, "%d:%02d", (int)(secs / 60), (int)(secs % 60));
    return buf;
}

static void pane_background(struct canvas *c, int x, int y, int w, int h, px tint)
{
    gfx_vgradient(c, x, y, w, h / 2, tint, px_mix(C_BG, tint, 90));
    gfx_vgradient(c, x, y + h / 2, w, h - h / 2, px_mix(C_BG, tint, 90), C_BG);
}

static void play_glyph(struct canvas *c, int x, int y, int h, px color)
{
    int j;
    for (j = 0; j < h; j++) {
        int w = (j < h / 2 ? j : h - 1 - j) * 2 + 1;
        gfx_fill(c, x, y + j, w > h ? h : w, 1, color);
    }
}

static void heart(struct canvas *c, int x, int y, int w, px color)
{
    static unsigned char masks[4][32 * 30];
    static int sizes[4], next;
    int slot = -1, h = w * 10 / 11, k;
    if (w > 32)
        return;
    for (k = 0; k < 4; k++)
        if (sizes[k] == w)
            slot = k;
    if (slot < 0) {
        int i, j, sx, sy;
        unsigned char *m;
        slot = next;
        next = (next + 1) % 4;
        m = masks[slot];
        for (j = 0; j < h; j++) {
            for (i = 0; i < w; i++) {
                int hits = 0;
                for (sy = 0; sy < 4; sy++) {
                    for (sx = 0; sx < 4; sx++) {
                        int qx = ((i * 4 + sx) * 2 + 1) * 11 / w, qy = ((j * 4 + sy) * 2 + 1) * 11 / w;
                        int l = (qx - 24) * (qx - 24) + (qy - 24) * (qy - 24);
                        int r = (qx - 64) * (qx - 64) + (qy - 24) * (qy - 24);
                        bool tri = qy >= 28 && qy <= 78 && qx >= 4 + (qy - 28) * 40 / 50 && qx <= 84 - (qy - 28) * 40 / 50;
                        if (l <= 20 * 20 || r <= 20 * 20 || tri)
                            hits++;
                    }
                }
                m[j * w + i] = hits >= 16 ? 255 : hits * 16;
            }
        }
        sizes[slot] = w;
    }
    gfx_alpha_mask(c, x, y, masks[slot], w, h, w, color, 255);
}

static const short icon_shuffle[] = {
    20, 50, 55, 50, 75, 60, 90, 80, 105, 110, 120, 135, 140, 148, 170, 150, 205, 150, ICON_BREAK,
    178, 122, 206, 150, 178, 178, ICON_BREAK,
    20, 150, 55, 150, 75, 140, 90, 120, 105, 90, 120, 65, 140, 52, 170, 50, 205, 50, ICON_BREAK,
    178, 22, 206, 50, 178, 78, ICON_END
};
static const short icon_repeat[] = {
    30, 112, 30, 82, 40, 58, 60, 46, 200, 46, ICON_BREAK, 176, 22, 202, 46, 176, 70, ICON_BREAK,
    210, 88, 210, 118, 200, 142, 180, 154, 40, 154, ICON_BREAK, 64, 130, 38, 154, 64, 178, ICON_END
};
static const short icon_speaker[] = {
    30, 75, 70, 75, 120, 35, 120, 165, 70, 125, 30, 125, 30, 75, ICON_BREAK,
    160, 70, 175, 100, 160, 130, ICON_BREAK, 190, 45, 215, 100, 190, 155, ICON_END
};
static const short icon_repeat_one[] = {
    30, 112, 30, 82, 40, 58, 60, 46, 200, 46, ICON_BREAK, 176, 22, 202, 46, 176, 70, ICON_BREAK,
    210, 88, 210, 118, 200, 142, 180, 154, 40, 154, ICON_BREAK, 64, 130, 38, 154, 64, 178, ICON_BREAK,
    106, 88, 122, 78, 122, 126, ICON_END
};

static void art_with_shadow(struct canvas *c, int x, int y, const px *art, int size, int r)
{
    gfx_round_rect(c, x - 1, y + 3, size + 2, size + 2, r + 1, C_BLACK, 80);
    gfx_blit_rounded(c, x, y, art, size, size, r);
}

static void blit_crop(struct canvas *c, int x, int y, const px *src, int sw, int cw, int ch, int r)
{
    static px tmp[76 * 76];
    int j, ox = (sw - cw) / 2;
    for (j = 0; j < ch; j++)
        memcpy(&tmp[j * cw], &src[(j + ox) * sw + ox], cw * sizeof(px));
    gfx_blit_rounded(c, x, y, tmp, cw, ch, r);
}

static px avg4(px a, px b, px c, px d)
{
    unsigned r = ((a >> 11) + (b >> 11) + (c >> 11) + (d >> 11) + 2) >> 2;
    unsigned g = (((a >> 5) & 63) + ((b >> 5) & 63) + ((c >> 5) & 63) + ((d >> 5) & 63) + 2) >> 2;
    unsigned bl = ((a & 31) + (b & 31) + (c & 31) + (d & 31) + 2) >> 2;
    return (px)((r << 11) | (g << 5) | bl);
}

static void halve_into(const px *src, int sw, px *dst, int stride)
{
    int x, y, hw = sw / 2;
    for (y = 0; y < hw; y++) {
        for (x = 0; x < hw; x++) {
            const px *p = &src[y * 2 * sw + x * 2];
            dst[y * stride + x] = avg4(p[0], p[1], p[sw], p[sw + 1]);
        }
    }
}

static int playlist_albums(int pl, int *out)
{
    const struct lib_playlist *p = lib_playlist(pl);
    int i, j, n = 0;
    for (i = 0; i < (int)p->n_songs && n < 4; i++) {
        int a = lib_song(lib_playlist_song(p, i))->album;
        for (j = 0; j < n && out[j] != a; j++)
            ;
        if (j == n)
            out[n++] = a;
    }
    return n;
}

/* A playlist's cover: its first four albums in a grid, or its first album when it spans fewer. */
static const px *playlist_art(int pl, int size)
{
    static px grid32[32 * 32], grid76[76 * 76], grey[76 * 76];
    static int grid76_of = -1;
    int albums[4], n = playlist_albums(pl, albums), i;
    if (n == 0) {
        for (i = 0; i < 76 * 76; i++)
            grey[i] = RGB(0x363A41);
        return grey;
    }
    if (n < 4)
        return size == 32 ? lib_thumb(albums[0]) : lib_art76(albums[0]);
    if (size == 32) {
        for (i = 0; i < 4; i++)
            halve_into(lib_thumb(albums[i]), 32, &grid32[(i / 2) * 16 * 32 + (i % 2) * 16], 32);
        return grid32;
    }
    if (grid76_of != pl) {
        for (i = 0; i < 4; i++)
            halve_into(lib_art76(albums[i]), 76, &grid76[(i / 2) * 38 * 76 + (i % 2) * 38], 76);
        grid76_of = pl;
    }
    return grid76;
}

static const px *favorites_art(int size)
{
    static px buf32[32 * 32], buf76[76 * 76], buf116[116 * 116];
    static bool made[3];
    int k = size == 32 ? 0 : size == 76 ? 1 : 2, hw;
    px *buf = k == 0 ? buf32 : k == 1 ? buf76 : buf116;
    struct canvas t;
    if (!made[k]) {
        canvas_init(&t, buf, size, size);
        gfx_vgradient(&t, 0, 0, size, size, px_mix(C_ACCENT, C_WHITE, 31), px_mix(C_ACCENT, C_BLACK, 140));
        hw = size * 2 / 5 > 32 ? 32 : size * 2 / 5;
        heart(&t, (size - hw) / 2, (size - hw * 10 / 11) / 2 + 1, hw, C_WHITE);
        made[k] = true;
    }
    return buf;
}

static void empty_note(struct canvas *c, int xo, const char *what)
{
    font_draw_centered(c, &font_row, xo + SCREEN_W / 2, 118, what, C_WHITE, 280);
    font_draw_centered(c, &font_sub, xo + SCREEN_W / 2, 136, "Sync music from your computer to add some.", C_GREY, 300);
}

static void draw_menu(struct canvas *c, struct view *v, int xo, long now, bool *running)
{
    int i, py = anim_value(&v->pill, now, running);
    int rx = xo + MENU_W, cx = rx + (SCREEN_W - MENU_W) / 2;
    int n_albums = lib_album_count(), pl_albums[4], n_pl = 0;
    const char *title = menu_titles[v->sel], *sub = "";
    char subbuf[48];
    px tint = RGB(0x363A41);

    gfx_fill(c, xo, 0, MENU_W, SCREEN_H, C_BG);
    gfx_round_rect(c, xo + 5, py / 16, MENU_W - 10, MENU_ROW_H - 2, 7, C_ACCENT, 255);
    for (i = 0; i < v->count; i++) {
        int y = MENU_TOP + i * MENU_ROW_H;
        font_draw(c, &font_menu, xo + 14, y + 16, menu_titles[i], C_WHITE, MENU_W - 40);
        gfx_chevron(c, xo + MENU_W - 20, y + 6, i == v->sel ? C_WHITE : C_TERT);
    }

    if (v->sel == M_NOW && player_song() >= 0) {
        const struct lib_song *s = lib_song(player_song());
        tint = tint_of(s->album);
        title = lib_str(s->title);
        sub = lib_str(s->artist);
    } else if (v->sel == M_PLAYLISTS) {
        if (lib_playlist_count() > 0)
            n_pl = playlist_albums(0, pl_albums);
        tint = n_pl ? tint_of(pl_albums[0]) : px_mix(C_ACCENT, C_BLACK, 90);
        snprintf(subbuf, sizeof(subbuf), "%d playlists", lib_playlist_count() + 1);
        sub = subbuf;
    } else if (n_albums > 0) {
        int a = lib_album_by_title(0);
        tint = tint_of(v->sel == M_SONGS ? lib_album_by_title(n_albums - 1) : a);
        if (v->sel == M_ALBUMS || v->sel == M_SONGS)
            snprintf(subbuf, sizeof(subbuf), v->sel == M_ALBUMS ? "%d albums" : "%d songs",
                     v->sel == M_ALBUMS ? n_albums : lib_song_count());
        else if (v->sel == M_ARTISTS)
            snprintf(subbuf, sizeof(subbuf), "%d artists", lib_artist_count());
        else
            snprintf(subbuf, sizeof(subbuf), "%d songs", lib_song_count());
        sub = subbuf;
    }
    pane_background(c, rx, 0, SCREEN_W - MENU_W, SCREEN_H, tint);
    gfx_fill_alpha(c, rx, 0, 1, SCREEN_H, C_WHITE, 13);
    if (v->sel == M_PLAYLISTS) {
        if (n_pl == 4) {
            for (i = 0; i < 4; i++)
                blit_crop(c, rx + 15 + (i % 2) * 62, 34 + (i / 2) * 62, lib_art76(pl_albums[i]), 76, 58, 58, 6);
        } else
            art_with_shadow(c, rx + 17, 36, n_pl ? lib_art116(pl_albums[0]) : favorites_art(116), 116, 10);
    } else if (n_albums > 0) {
        if (v->sel == M_ALBUMS || v->sel == M_SONGS) {
            for (i = 0; i < 4; i++) {
                int k = v->sel == M_SONGS ? n_albums - 1 - i : i;
                if (k < 0 || k >= n_albums)
                    k = 0;
                blit_crop(c, rx + 15 + (i % 2) * 62, 34 + (i / 2) * 62, lib_art76(lib_album_by_title(k)), 76, 58, 58, 6);
            }
        } else {
            int a = v->sel == M_NOW && player_song() >= 0 ? lib_song(player_song())->album
                  : v->sel == M_SHUFFLE ? lib_album_by_title(n_albums / 2) : lib_album_by_title(0);
            art_with_shadow(c, rx + 17, 36, lib_art116(a), 116, v->sel == M_ARTISTS ? 58 : 10);
        }
    }
    font_draw_centered(c, &font_title, cx, 176, title, C_WHITE, 134);
    font_draw_centered(c, &font_sub, cx, 192, sub, C_GREY, 134);
}

static void list_row(struct view *v, int i, const px **art, bool *round, const char **title, const char **sub, char *detail)
{
    *round = false;
    detail[0] = 0;
    if (v->kind == V_ALBUMS) {
        const struct lib_album *a = lib_album(v->items[i]);
        *art = lib_thumb(v->items[i]);
        *title = lib_str(a->title);
        if (v->arg >= 0) {
            static char year[8];
            snprintf(year, sizeof(year), "%d", a->year);
            *sub = a->year ? year : "";
        } else
            *sub = lib_str(a->artist);
    } else if (v->kind == V_PLAYLISTS) {
        static char n[16];
        int count = i == 0 ? lib_starred_count() : (int)lib_playlist(i - 1)->n_songs;
        *art = i == 0 ? favorites_art(32) : playlist_art(i - 1, 32);
        *title = i == 0 ? "Favorites" : lib_str(lib_playlist(i - 1)->name);
        snprintf(n, sizeof(n), count == 1 ? "%d song" : "%d songs", count);
        *sub = n;
    } else if (v->kind == V_ARTISTS) {
        static char n[16];
        int j, count = 0, first = -1;
        for (j = 0; j < lib_album_count(); j++)
            if (lib_album(j)->artist_idx == i) {
                if (first < 0)
                    first = j;
                count++;
            }
        *art = lib_thumb(first < 0 ? 0 : first);
        *round = true;
        *title = lib_artist(i);
        snprintf(n, sizeof(n), count == 1 ? "%d album" : "%d albums", count);
        *sub = n;
    } else {
        const struct lib_song *s = lib_song(lib_song_by_title(i));
        *art = lib_thumb(s->album);
        *title = lib_str(s->title);
        *sub = lib_str(s->artist);
        fmt_time(detail, s->duration);
    }
}

static void draw_list(struct canvas *c, struct view *v, int xo, long now, bool *running)
{
    int i, scroll = anim_value(&v->scroller, now, running) / 16;
    int py = anim_value(&v->pill, now, running) / 16 - scroll;
    char detail[12];

    gfx_fill(c, xo, 0, SCREEN_W, SCREEN_H, C_BG);
    if (v->count == 0) {
        empty_note(c, xo, v->kind == V_SONGS ? "No songs yet" : v->kind == V_ARTISTS ? "No artists yet" : "No albums yet");
        return;
    }
    gfx_round_rect(c, xo + 5, py, SCREEN_W - 10, LIST_ROW_H - 2, 8, C_ACCENT, 255);
    for (i = 0; i < v->count; i++) {
        int y = LIST_TOP + i * LIST_ROW_H - scroll, tw = 236;
        bool on = i == v->sel, round;
        const px *art;
        const char *title, *sub;
        if (y > SCREEN_H || y + LIST_ROW_H < 0)
            continue;
        list_row(v, i, &art, &round, &title, &sub, detail);
        gfx_blit_rounded(c, xo + 11, y + 4, art, 32, 32, round ? 16 : 5);
        if (detail[0]) {
            int dw = font_width(&font_sub, detail);
            font_draw(c, &font_sub, xo + SCREEN_W - 13 - dw, y + 25, detail, on ? C_ONSUB : C_GREY, 0);
            tw = SCREEN_W - 13 - dw - 8 - 52;
        } else
            gfx_chevron(c, xo + SCREEN_W - 20, y + 15, on ? C_WHITE : C_TERT);
        font_draw(c, &font_row, xo + 52, y + 18, title, C_WHITE, tw);
        font_draw(c, &font_sub, xo + 52, y + 33, sub, on ? C_ONSUB : C_GREY, tw);
    }
    if (v->kind == V_SONGS && TIME_BEFORE(now, letter_until) && v == &stack[depth - 1]) {
        *running = true;
        gfx_round_rect(c, xo + 126, 97, 68, 68, 15, RGB(0x24272C), 240);
        font_draw_centered(c, &font_letter, xo + 160, 144, letter, C_WHITE, 0);
    }
}

static void draw_pill(struct canvas *c, int x, int y, const char *label, bool on, bool play)
{
    int w = font_width(&font_title, label) + (play ? 36 : 26);
    gfx_round_rect(c, x, y, w, 26, 13, on ? C_ACCENT : C_WHITE, on ? 255 : 36);
    if (play)
        play_glyph(c, x + 12, y + 8, 10, C_WHITE);
    font_draw(c, &font_title, x + (play ? 26 : 13), y + 17, label, C_WHITE, 0);
}

static int coll_len(const struct view *v)
{
    return v->kind == V_ALBUM ? lib_album(v->arg)->n_songs : v->count - 2;
}

static int coll_song(const struct view *v, int i)
{
    if (v->kind == V_ALBUM)
        return lib_album(v->arg)->first_song + i;
    return v->arg >= 0 ? lib_playlist_song(lib_playlist(v->arg), i) : v->items[i];
}

static int draw_coll(struct canvas *c, struct view *v, int xo, long now, bool *running)
{
    bool album = v->kind == V_ALBUM;
    int i, n = coll_len(v), scroll = anim_value(&v->scroller, now, running) / 16;
    int py = anim_value(&v->pill, now, running) / 16 - scroll;
    int cur = player_song(), rh = album ? TRACK_ROW_H : LIST_ROW_H, ty;
    char meta[64], dur[12], num[12];
    const char *title, *sub = NULL;
    const px *art;
    long total = 0;
    px tint;

    for (i = 0; i < n; i++)
        total += lib_song(coll_song(v, i))->duration;
    if (album) {
        const struct lib_album *a = lib_album(v->arg);
        if (a->year)
            snprintf(meta, sizeof(meta), "%d · %d songs · %ld min", a->year, n, (total + 30) / 60);
        else
            snprintf(meta, sizeof(meta), "%d songs · %ld min", n, (total + 30) / 60);
        title = lib_str(a->title);
        sub = lib_str(a->artist);
        tint = a->tint;
        art = lib_art76(v->arg);
    } else {
        int first[4];
        snprintf(meta, sizeof(meta), n == 1 ? "%d song · %ld min" : "%d songs · %ld min", n, (total + 30) / 60);
        title = v->arg >= 0 ? lib_str(lib_playlist(v->arg)->name) : "Favorites";
        tint = v->arg < 0 ? px_mix(C_ACCENT, C_BLACK, 90)
             : playlist_albums(v->arg, first) ? tint_of(first[0]) : RGB(0x363A41);
        art = v->arg >= 0 ? playlist_art(v->arg, 76) : favorites_art(76);
    }

    gfx_fill(c, xo, 0, SCREEN_W, SCREEN_H, C_BG);
    gfx_vgradient(c, xo, -scroll, SCREEN_W, 64, tint, px_mix(tint, C_BG, 77));
    gfx_vgradient(c, xo, 64 - scroll, SCREEN_W, 106, px_mix(tint, C_BG, 77), C_BG);
    art_with_shadow(c, xo + 12, 32 - scroll, art, 76, 8);
    ty = (album ? 44 : 52) - scroll;
    font_draw(c, &font_small, xo + 100, ty, album ? "ALBUM" : "PLAYLIST", px_mix(tint, C_WHITE, 190), 0);
    font_draw(c, &font_head, xo + 100, ty + 20, title, C_WHITE, 208);
    font_draw(c, &font_title, xo + 100, ty + 37, sub ? sub : meta, C_WHITE, 208);
    if (sub)
        font_draw(c, &font_small, xo + 100, ty + 53, meta, px_mix(tint, C_WHITE, 175), 208);
    draw_pill(c, xo + 12, PILLS_Y - scroll, "Play", v->sel == 0, true);
    draw_pill(c, xo + 12 + font_width(&font_title, "Play") + 44, PILLS_Y - scroll, "Shuffle", v->sel == 1, false);

    if (n == 0)
        font_draw_centered(c, &font_sub, xo + SCREEN_W / 2, TRACKS_TOP + 22 - scroll,
                           "Star songs in Now Playing to add them here.", C_GREY, 300);
    if (v->sel >= 2)
        gfx_round_rect(c, xo + 5, py, SCREEN_W - 10, rh - 2, album ? 7 : 8, C_ACCENT, 255);
    for (i = 0; i < n; i++) {
        int song = coll_song(v, i), y = TRACKS_TOP + i * rh - scroll, dw, tw;
        const struct lib_song *s = lib_song(song);
        bool on = v->sel == i + 2;
        if (y > SCREEN_H || y + rh < 0)
            continue;
        fmt_time(dur, s->duration);
        dw = font_width(&font_sub, dur);
        if (!album) {
            tw = SCREEN_W - 52 - 13 - dw - 8;
            gfx_blit_rounded(c, xo + 11, y + 4, lib_thumb(s->album), 32, 32, 5);
            font_draw(c, &font_row, xo + 52, y + 18, lib_str(s->title), song == cur && !on ? C_ACCENT : C_WHITE, tw);
            font_draw(c, &font_sub, xo + 52, y + 33, lib_str(s->artist), on ? C_ONSUB : C_GREY, tw);
            font_draw(c, &font_sub, xo + SCREEN_W - 13 - dw, y + 25, dur, on ? C_ONSUB : C_GREY, 0);
            continue;
        }
        if (song == cur) {
            px bar = on ? C_WHITE : C_ACCENT;
            gfx_fill(c, xo + 15, y + 12, 2, 7, bar);
            gfx_fill(c, xo + 19, y + 8, 2, 11, bar);
            gfx_fill(c, xo + 23, y + 10, 2, 9, bar);
        } else {
            snprintf(num, sizeof(num), "%d", s->track ? s->track : i + 1);
            font_draw(c, &font_small, xo + 27 - font_width(&font_small, num), y + 17, num, on ? C_ONSUB : C_TERT, 0);
        }
        font_draw(c, &font_row, xo + 35, y + 18, lib_str(s->title), C_WHITE, SCREEN_W - 35 - 13 - dw - 8);
        font_draw(c, &font_sub, xo + SCREEN_W - 13 - dw, y + 17, dur, on ? C_ONSUB : C_GREY, 0);
    }
    return scroll;
}

static void quadrant_color(const px *src, int qx, int qy, int out[3])
{
    long r = 0, g = 0, b = 0;
    int x, y, n = 0, lum;
    for (y = qy * 15; y < qy * 15 + 15; y++) {
        for (x = qx * 20; x < qx * 20 + 20; x++) {
            px p = src[y * 40 + x];
            r += ((p >> 11) & 31) * 255 / 31;
            g += ((p >> 5) & 63) * 255 / 63;
            b += (p & 31) * 255 / 31;
            n++;
        }
    }
    out[0] = r / n;
    out[1] = g / n;
    out[2] = b / n;
    lum = (54 * out[0] + 183 * out[1] + 19 * out[2]) >> 8;
    if (lum > 82) {
        out[0] = out[0] * 82 / lum;
        out[1] = out[1] * 82 / lum;
        out[2] = out[2] * 82 / lum;
    }
}

static void build_np_background(int album)
{
    static const unsigned char bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    const px *src = lib_blur(album);
    int corner[4][3], x, y, ch;
    quadrant_color(src, 0, 0, corner[0]);
    quadrant_color(src, 1, 0, corner[1]);
    quadrant_color(src, 0, 1, corner[2]);
    quadrant_color(src, 1, 1, corner[3]);
    for (y = 0; y < SCREEN_H; y++) {
        int fy = y * 256 / (SCREEN_H - 1);
        int keep = 230 - y * 150 / SCREEN_H;
        for (x = 0; x < SCREEN_W; x++) {
            int fx = x * 256 / (SCREEN_W - 1), c[3];
            int d = bayer[y & 3][x & 3];
            for (ch = 0; ch < 3; ch++) {
                int top = corner[0][ch] + (corner[1][ch] - corner[0][ch]) * fx / 256;
                int bot = corner[2][ch] + (corner[3][ch] - corner[2][ch]) * fx / 256;
                int v = top + (bot - top) * fy / 256;
                c[ch] = 9 + (v - 9) * keep / 256;
            }
            c[0] = (c[0] + d / 2) >> 3;
            c[1] = (c[1] + d / 4) >> 2;
            c[2] = (c[2] + d / 2) >> 3;
            np_bg[y * SCREEN_W + x] = (px)(((c[0] > 31 ? 31 : c[0]) << 11) | ((c[1] > 63 ? 63 : c[1]) << 5) | (c[2] > 31 ? 31 : c[2]));
        }
    }
    np_bg_album = album;
}

static void draw_now(struct canvas *c, int xo)
{
    int song = player_song();
    const struct lib_song *s;
    char el[12], rem[13], pos[48];
    int i, lines;
    long elapsed, length;

    if (song < 0) {
        gfx_fill(c, xo, 0, SCREEN_W, SCREEN_H, C_BG);
        font_draw_centered(c, &font_row, xo + SCREEN_W / 2, 124, "Nothing playing", C_GREY, 0);
        return;
    }
    s = lib_song(song);
    if (np_bg_album != s->album)
        build_np_background(s->album);
    gfx_blit(c, xo, 0, np_bg, SCREEN_W, SCREEN_H);
    art_with_shadow(c, xo + 14, 30, lib_art152(s->album), 152, 12);

    snprintf(pos, sizeof(pos), "%d of %d", player_position() + 1, player_queue_length());
    i = font_draw(c, &font_small, xo + 180, 46, pos, RGB(0xB4B6BB), 128) + 7;
    if (player_shuffled()) {
        gfx_icon(c, i, 37, 13, icon_shuffle, 22, RGB(0xB4B6BB));
        i += 19;
    }
    if (player_repeat()) {
        gfx_icon(c, i, 37, 13, player_repeat() == 2 ? icon_repeat_one : icon_repeat, 22, RGB(0xB4B6BB));
        i += 19;
    }
    if (lib_starred(song))
        heart(c, i, 38, 11, C_ACCENT);
    lines = font_draw_wrapped(c, &font_np, xo + 180, 70, lib_str(s->title), C_WHITE, 128, 21, 3);
    font_draw(c, &font_title, xo + 180, 70 + lines * 21 + 1, lib_str(s->artist), RGB(0xE6E7E9), 128);
    font_draw(c, &font_sub, xo + 180, 70 + lines * 21 + 17, lib_str(lib_album(s->album)->title), RGB(0xB4B6BB), 128);

    if (np_opts) {
        bool on[3];
        on[0] = player_shuffled();
        on[1] = player_repeat() != 0;
        on[2] = lib_starred(song);
        for (i = 0; i < 3; i++) {
            int x = xo + 14 + i * 99;
            if (i == opt_sel)
                gfx_round_rect(c, x - 2, 194, 98, 32, 16, C_WHITE, 255);
            gfx_round_rect(c, x, 196, 94, 28, 14, on[i] ? C_ACCENT : RGB(0x2A2B30), 255);
            if (i == 0)
                gfx_icon(c, x + 36, 201, 22, icon_shuffle, 18, C_WHITE);
            else if (i == 1)
                gfx_icon(c, x + 36, 201, 22, player_repeat() == 2 ? icon_repeat_one : icon_repeat, 18, C_WHITE);
            else
                heart(c, x + 38, 202, 18, C_WHITE);
        }
    } else if (TIME_BEFORE(current_tick, volume_until)) {
        int lo = sound_min(SOUND_VOLUME), hi = sound_max(SOUND_VOLUME);
        int pct = hi > lo ? (global_status.volume - lo) * 100 / (hi - lo) : 0;
        gfx_icon(c, xo + 14, 202, 14, icon_speaker, 18, RGB(0xB4B6BB));
        gfx_round_rect(c, xo + 36, 207, 270, 5, 3, C_WHITE, 56);
        gfx_round_rect(c, xo + 36, 207, 270 * pct / 100, 5, 3, C_WHITE, 255);
    } else {
        elapsed = player_elapsed_ms();
        length = player_length_ms();
        gfx_round_rect(c, xo + 14, 200, 292, 5, 3, C_WHITE, 56);
        if (length > 0)
            gfx_round_rect(c, xo + 14, 200, (int)(292 * (elapsed / 100) / (length / 100 ? length / 100 : 1)), 5, 3, C_WHITE, 255);
        fmt_time(el, elapsed / 1000);
        rem[0] = '-';
        fmt_time(rem + 1, (length - elapsed) / 1000);
        font_draw(c, &font_small, xo + 14, 222, el, RGB(0xB4B6BB), 0);
        font_draw(c, &font_small, xo + 306 - font_width(&font_small, rem), 222, rem, RGB(0xB4B6BB), 0);
    }
}

static void draw_bar(struct canvas *c, const char *title, bool solid)
{
    int level = battery_level();
    int bx = SCREEN_W - 28;
    if (solid)
        gfx_fill_alpha(c, 0, 0, SCREEN_W, BAR_H, C_BG, 220);
    font_draw(c, &font_title, 11, 15, title, C_WHITE, SCREEN_W - 70);
    if (player_active()) {
        if (player_playing())
            play_glyph(c, bx - 14, 7, 9, C_ACCENT);
        else {
            gfx_fill(c, bx - 14, 7, 2, 8, C_GREY);
            gfx_fill(c, bx - 10, 7, 2, 8, C_GREY);
        }
    }
    if (level < 0)
        level = 100;
    gfx_round_rect(c, bx, 6, 18, 10, 3, C_WHITE, 140);
    gfx_round_rect(c, bx + 1, 7, 16, 8, 2, solid ? C_BG : RGB(0x1A1B1F), 255);
    gfx_round_rect(c, bx + 2, 8, 2 + 12 * level / 100, 6, 1, C_WHITE, 255);
    gfx_fill_alpha(c, bx + 18, 9, 2, 4, C_WHITE, 140);
}

static bool render(long now)
{
    bool running = false;
    int i, pos = anim_value(&strip, now, &running), album_scroll = 0;
    struct view *top = &stack[depth - 1];
    const char *title = "Sleeve";
    bool solid = true;

    if (np_opts && (top->kind != V_NOW || TIME_AFTER(now, opts_until)))
        np_opts = false;
    for (i = 0; i < visible; i++) {
        struct view *v = &stack[i];
        int xo = i * SCREEN_W - pos / 16;
        if (xo <= -SCREEN_W || xo >= SCREEN_W)
            continue;
        canvas_clip(&frame, xo, 0, xo + SCREEN_W, SCREEN_H);
        if (v->kind == V_MENU)
            draw_menu(&frame, v, xo, now, &running);
        else if (v->kind == V_ALBUM || v->kind == V_PLAYLIST) {
            int sc = draw_coll(&frame, v, xo, now, &running);
            if (v == top)
                album_scroll = sc;
        } else if (v->kind == V_NOW)
            draw_now(&frame, xo);
        else
            draw_list(&frame, v, xo, now, &running);
    }
    canvas_unclip(&frame);

    if (top->kind == V_PLAYLISTS)
        title = "Playlists";
    else if (top->kind == V_ALBUMS)
        title = top->arg >= 0 ? lib_artist(top->arg) : "Albums";
    else if (top->kind == V_ARTISTS)
        title = "Artists";
    else if (top->kind == V_SONGS)
        title = "Songs";
    else if (top->kind == V_NOW) {
        title = "Now Playing";
        solid = false;
    } else if (top->kind == V_ALBUM) {
        solid = album_scroll > 84;
        title = solid ? lib_str(lib_album(top->arg)->title) : "";
    } else if (top->kind == V_PLAYLIST) {
        solid = album_scroll > 84;
        title = !solid ? "" : top->arg >= 0 ? lib_str(lib_playlist(top->arg)->name) : "Favorites";
    }
    draw_bar(&frame, title, solid);
    if (!running)
        visible = depth;
    return running;
}

static int row_y(const struct view *v, int i)
{
    if (v->kind == V_MENU)
        return MENU_TOP + i * MENU_ROW_H;
    if (v->kind == V_ALBUM)
        return i < 2 ? PILLS_Y : TRACKS_TOP + (i - 2) * TRACK_ROW_H;
    if (v->kind == V_PLAYLIST)
        return i < 2 ? PILLS_Y : TRACKS_TOP + (i - 2) * LIST_ROW_H;
    return LIST_TOP + i * LIST_ROW_H;
}

static int row_h(const struct view *v)
{
    return v->kind == V_MENU ? MENU_ROW_H : v->kind == V_ALBUM ? TRACK_ROW_H : LIST_ROW_H;
}

static void song_letter(int k)
{
    const char *t = lib_str(lib_song(lib_song_by_title(k))->title);
    char ch;
    if (!strncasecmp(t, "the ", 4))
        t += 4;
    ch = *t;
    if (ch >= 'a' && ch <= 'z')
        ch -= 32;
    letter[0] = (ch >= 'A' && ch <= 'Z') ? ch : '#';
    letter[1] = 0;
}

static void step(int d, long now)
{
    struct view *v = &stack[depth - 1];
    int sel, y, h, scroll = v->scroll, mag = 1;

    if (v->kind == V_NOW && np_opts) {
        opt_sel += d;
        if (opt_sel < 0)
            opt_sel = 0;
        if (opt_sel > 2)
            opt_sel = 2;
        opts_until = now + OPTS_TICKS;
        return;
    }
    if (v->kind == V_NOW) {
        adjust_volume(d);
        volume_until = now + VOLUME_TICKS;
        return;
    }
    streak = now - last_step < 12 ? streak + 1 : 0;
    last_step = now;
    if (v->count > 40)
        mag = streak > 30 ? 4 : streak > 12 ? 2 : 1;
    sel = v->sel + d * mag;
    if (sel < 0)
        sel = 0;
    if (sel >= v->count)
        sel = v->count - 1;
    if (sel == v->sel || v->count == 0)
        return;
    v->sel = sel;
    y = row_y(v, sel);
    h = row_h(v);
    if (y - scroll < LIST_TOP + 2)
        scroll = y - (LIST_TOP + 2);
    if (y + h - scroll > SCREEN_H - 4)
        scroll = y + h - (SCREEN_H - 4);
    if (scroll < 0 || v->kind == V_MENU || ((v->kind == V_ALBUM || v->kind == V_PLAYLIST) && sel < 2))
        scroll = 0;
    anim_to(&v->pill, (y + 1) * 16, streak > 3 ? 3 : PILL_TICKS, now);
    if (scroll != v->scroll) {
        v->scroll = scroll;
        anim_to(&v->scroller, scroll * 16, streak > 3 ? 3 : SCROLL_TICKS, now);
    }
    if (v->kind == V_SONGS && streak >= 3) {
        song_letter(sel);
        letter_until = now + LETTER_TICKS;
    }
}

static int favorite_songs(int *out, int max)
{
    int i, n = 0;
    for (i = 0; i < lib_song_count() && n < max; i++)
        if (lib_starred(i))
            out[n++] = i;
    return n;
}

static struct view *push(int kind, int arg, long now)
{
    struct view *v;
    int i;
    if (depth >= MAX_DEPTH)
        return NULL;
    v = &stack[depth++];
    v->kind = kind;
    v->arg = arg;
    v->sel = 0;
    v->scroll = 0;
    v->count = 0;
    if (kind == V_ALBUMS) {
        for (i = 0; i < lib_album_count() && v->count < MAX_ITEMS; i++) {
            int a = arg >= 0 ? i : lib_album_by_title(i);
            if (arg < 0 || lib_album(a)->artist_idx == arg)
                v->items[v->count++] = a;
        }
    } else if (kind == V_ARTISTS)
        v->count = lib_artist_count();
    else if (kind == V_SONGS)
        v->count = lib_song_count();
    else if (kind == V_ALBUM)
        v->count = 2 + lib_album(arg)->n_songs;
    else if (kind == V_PLAYLISTS)
        v->count = 1 + lib_playlist_count();
    else if (kind == V_PLAYLIST && arg >= 0)
        v->count = 2 + ((int)lib_playlist(arg)->n_songs > MAX_SONGS ? MAX_SONGS : (int)lib_playlist(arg)->n_songs);
    else if (kind == V_PLAYLIST)
        v->count = 2 + favorite_songs(v->items, MAX_ITEMS);
    anim_set(&v->pill, (row_y(v, kind == V_ALBUM || kind == V_PLAYLIST ? 2 : 0) + 1) * 16);
    anim_set(&v->scroller, 0);
    visible = depth;
    anim_to(&strip, (depth - 1) * SCREEN_W * 16, SLIDE_TICKS, now);
    return v;
}

static void pop(long now)
{
    struct view *v;
    if (depth <= 1)
        return;
    depth--;
    v = &stack[depth - 1];
    if (v->kind == V_PLAYLIST && v->arg < 0) {
        v->count = 2 + favorite_songs(v->items, MAX_ITEMS);
        if (v->sel >= v->count) {
            v->sel = v->count - 1;
            v->scroll = 0;
            anim_set(&v->scroller, 0);
            anim_set(&v->pill, (row_y(v, v->sel < 2 ? 2 : v->sel) + 1) * 16);
        }
    }
    anim_to(&strip, (depth - 1) * SCREEN_W * 16, SLIDE_TICKS, now);
}

static void play_and_show(int n, int start, bool shuffle, long now)
{
    player_play(song_tmp, n, start, shuffle);
    push(V_NOW, 0, now);
}

static void select_item(long now)
{
    struct view *v = &stack[depth - 1];
    int i, n;
    if (v->kind == V_MENU) {
        n = lib_song_count();
        if (v->sel == M_PLAYLISTS)
            push(V_PLAYLISTS, 0, now);
        else if (v->sel == M_ALBUMS)
            push(V_ALBUMS, -1, now);
        else if (v->sel == M_ARTISTS)
            push(V_ARTISTS, 0, now);
        else if (v->sel == M_SONGS)
            push(V_SONGS, 0, now);
        else if (v->sel == M_SHUFFLE && n > 0) {
            if (n > MAX_SONGS)
                n = MAX_SONGS;
            for (i = 0; i < n; i++)
                song_tmp[i] = i;
            play_and_show(n, (int)(current_tick % n), true, now);
        } else if (v->sel == M_NOW)
            push(V_NOW, 0, now);
    } else if (v->kind == V_PLAYLISTS) {
        push(V_PLAYLIST, v->sel - 1, now);
    } else if (v->kind == V_ALBUMS && v->count) {
        push(V_ALBUM, v->items[v->sel], now);
    } else if (v->kind == V_ARTISTS && v->count) {
        push(V_ALBUMS, v->sel, now);
    } else if (v->kind == V_SONGS && v->count) {
        n = v->count > MAX_SONGS ? MAX_SONGS : v->count;
        for (i = 0; i < n; i++)
            song_tmp[i] = lib_song_by_title(i);
        play_and_show(n, v->sel, false, now);
    } else if (v->kind == V_NOW && player_song() >= 0) {
        if (!np_opts) {
            np_opts = true;
            opt_sel = 0;
        } else if (opt_sel == 0)
            player_set_shuffle(!player_shuffled());
        else if (opt_sel == 1)
            player_cycle_repeat();
        else
            lib_set_starred(player_song(), !lib_starred(player_song()));
        opts_until = now + OPTS_TICKS;
    } else if (v->kind == V_ALBUM || v->kind == V_PLAYLIST) {
        n = coll_len(v);
        if (n > MAX_SONGS)
            n = MAX_SONGS;
        if (n == 0)
            return;
        for (i = 0; i < n; i++)
            song_tmp[i] = coll_song(v, i);
        if (v->sel == 1)
            play_and_show(n, (int)(current_tick % n), true, now);
        else
            play_and_show(n, v->sel >= 2 ? v->sel - 2 : 0, false, now);
    }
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
    else if (btn & BUTTON_MENU) {
        if (np_opts)
            np_opts = false;
        else
            pop(now);
    }
    else if (btn & BUTTON_PLAY)
        player_toggle();
    else if (btn & BUTTON_LEFT)
        player_prev();
    else if (btn & BUTTON_RIGHT)
        player_next();
}

#ifdef SIMULATOR
#include <stdlib.h>
#include "file.h"
#include "dir.h"

/* SLEEVE_SCRIPT drives the simulator: u d (wheel), s m p l r (buttons), w<ticks>, shot:<name> to simdisk/sleeve-shots, q (quit). */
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
    if (!strcmp(tok, "p")) return BUTTON_PLAY;
    if (!strcmp(tok, "l")) return BUTTON_LEFT;
    if (!strcmp(tok, "r")) return BUTTON_RIGHT;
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
    lib_load();
    memset(root, 0, sizeof(*root));
    root->kind = V_MENU;
    root->count = menu_count();
    anim_set(&root->pill, (MENU_TOP + 1) * 16);
    anim_set(&root->scroller, 0);
    depth = visible = 1;
    anim_set(&strip, 0);
    lcd_set_viewport(NULL);
#ifdef SIMULATOR
    script = getenv("SLEEVE_SCRIPT");
#endif

    for (;;) {
        long now = current_tick, btn;
        bool busy;
        root->count = menu_count();
        if (root->sel >= root->count) {
            root->sel = root->count - 1;
            anim_set(&root->pill, (MENU_TOP + root->sel * MENU_ROW_H + 1) * 16);
        }
        busy = render(now);
        lcd_bitmap(frame_buf, 0, 0, SCREEN_W, SCREEN_H);
        lcd_update();
#ifdef SIMULATOR
        if (script) {
            btn = script_next();
            if (btn == BUTTON_NONE)
                btn = button_get_w_tmo(1);
        } else
#endif
        btn = button_get_w_tmo(busy ? 1 : player_active() ? HZ / 5 : HZ);
        if (btn != BUTTON_NONE)
            handle(btn, current_tick);
    }
}
