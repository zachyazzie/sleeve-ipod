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
#include <stdio.h>
#include <string.h>
#include "file.h"
#include "misc.h"
#include "ata_idle_notify.h"
#include "string-extra.h"
#include "sleeve/library.h"

#define LIB_MAX_BYTES (2 * 1024 * 1024)
#define MAX_ALBUMS 1024
#define ART_HEADER 12
#define T32 (32 * 32)
#define T76 (76 * 76)
#define T116 (116 * 116)
#define TBLUR (40 * 30)
#define T152 (152 * 152)
#define ART_REC (T32 + T76 + T116 + TBLUR + T152)
#define ART_CACHE 6
#define PL_ART_HEADER 12
#define PL_ART_REC (T32 + T76 + T116)
#define MAX_PL_ART 256

struct lib_header {
    char magic[4];
    uint32_t version, n_albums, n_songs, n_artists, strings_off, strings_len, n_playlists;
};

static uint32_t lib_buf[LIB_MAX_BYTES / 4];
static const struct lib_header *hdr;
static const struct lib_album *albums;
static struct lib_song *songs;
static const uint32_t *artists, *album_order, *song_order, *playlist_songs;
static struct lib_playlist *playlists;
static const char *strings;
static uint32_t fingerprint;

static px thumbs[MAX_ALBUMS][T32];
static px blurs[MAX_ALBUMS][TBLUR];

struct art_slot {
    int album;
    unsigned long used;
    px a76[T76];
    px a116[T116];
    px a152[T152];
};
static struct art_slot cache[ART_CACHE];
static unsigned long use_clock;
static px blank76[T76], blank116[T116], blank152[T152];
static px pl_thumbs[MAX_PL_ART][T32];
static struct {
    int pl, size;
    px art[T116];
} pl_cache[2];

static bool read_at(int fd, long off, void *dst, long len)
{
    return lseek(fd, off, SEEK_SET) == off && read(fd, dst, len) == len;
}

#define FAVORITES_LOG SLEEVE_DIR "/favorites.log"
#define ONTHEGO_FILE SLEEVE_DIR "/onthego.txt"
#define MAX_OTG 1000

static int otg[MAX_OTG];
static int otg_n;

static int song_id(int song, char *buf, int size)
{
    const char *path = lib_str(songs[song].path), *slash = strrchr(path, '/'), *dot;
    int n;
    slash = slash ? slash + 1 : path;
    dot = strrchr(slash, '.');
    n = dot ? (int)(dot - slash) : (int)strlen(slash);
    if (n >= size)
        n = size - 1;
    memcpy(buf, slash, n);
    buf[n] = 0;
    return n;
}

static void apply_favorite(const char *id, bool on)
{
    char buf[64];
    int i;
    for (i = 0; i < (int)hdr->n_songs; i++) {
        song_id(i, buf, sizeof(buf));
        if (!strcmp(buf, id)) {
            if (on)
                songs[i].flags |= SONG_STARRED;
            else
                songs[i].flags &= ~SONG_STARRED;
        }
    }
}

static void replay_favorites(void)
{
    char line[80];
    int fd = open(FAVORITES_LOG, O_RDONLY), n;
    if (fd < 0)
        return;
    while ((n = read_line(fd, line, sizeof(line))) > 0) {
        if ((line[0] == '+' || line[0] == '-') && line[1])
            apply_favorite(line + 1, line[0] == '+');
    }
    close(fd);
}

static void load_onthego(void)
{
    static char ids[MAX_OTG][24];
    char line[80], id[64];
    int fd = open(ONTHEGO_FILE, O_RDONLY), lines = 0, i, j;
    otg_n = 0;
    if (fd < 0)
        return;
    while (read_line(fd, line, sizeof(line)) > 0 && lines < MAX_OTG) {
        strlcpy(ids[lines], line, sizeof(ids[0]));
        otg[lines++] = -1;
    }
    close(fd);
    for (i = 0; i < (int)hdr->n_songs; i++) {
        song_id(i, id, sizeof(id));
        for (j = 0; j < lines; j++)
            if (otg[j] < 0 && !strcmp(ids[j], id))
                otg[j] = i;
    }
    for (j = 0; j < lines; j++)
        if (otg[j] >= 0)
            otg[otg_n++] = otg[j];
}

static void save_onthego(void)
{
    char id[64];
    int fd, i;
    if (otg_n == 0) {
        remove(ONTHEGO_FILE);
        return;
    }
    fd = open(ONTHEGO_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    for (i = 0; i < otg_n; i++) {
        song_id(otg[i], id, sizeof(id));
        fdprintf(fd, "%s\n", id);
    }
    close(fd);
}

int lib_otg_count(void) { return otg_n; }
int lib_otg_song(int i) { return otg[i]; }

int lib_otg_add(const int *songs, int n)
{
    int i, added = 0;
    for (i = 0; i < n && otg_n < MAX_OTG; i++, added++)
        otg[otg_n++] = songs[i];
    save_onthego();
    return added;
}

void lib_otg_remove(int i)
{
    if (i < 0 || i >= otg_n)
        return;
    memmove(&otg[i], &otg[i + 1], (otg_n - i - 1) * sizeof(int));
    otg_n--;
    save_onthego();
}

void lib_otg_clear(void)
{
    otg_n = 0;
    save_onthego();
}

bool lib_starred(int song)
{
    return (songs[song].flags & SONG_STARRED) != 0;
}

int lib_starred_count(void)
{
    int i, n = 0;
    for (i = 0; hdr && i < (int)hdr->n_songs; i++)
        n += songs[i].flags & SONG_STARRED;
    return n;
}

static char fav_pending[2048];
static int fav_len;

/* Favorites changes are appended to the log once the disk next spins up, or before USB and power-off. */
static void flush_favorites(void)
{
    int fd;
    if (fav_len == 0)
        return;
    fd = open(FAVORITES_LOG, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        write(fd, fav_pending, fav_len);
        close(fd);
    }
    fav_len = 0;
}

void lib_set_starred(int song, bool on)
{
    char id[64];
    if (on == lib_starred(song))
        return;
    if (on)
        songs[song].flags |= SONG_STARRED;
    else
        songs[song].flags &= ~SONG_STARRED;
    song_id(song, id, sizeof(id));
    if (fav_len + (int)strlen(id) + 2 >= (int)sizeof(fav_pending))
        flush_favorites();
    fav_len += snprintf(fav_pending + fav_len, sizeof(fav_pending) - fav_len, "%c%s\n", on ? '+' : '-', id);
    register_storage_idle_func(flush_favorites);
}

bool lib_load(void)
{
    int fd, i;
    long size;
    const char *base;
    flush_favorites();
    hdr = NULL;
    fd = open(SLEEVE_DIR "/library.bin", O_RDONLY);
    if (fd < 0)
        return false;
    size = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);
    if (size < (long)sizeof(struct lib_header) || size > LIB_MAX_BYTES || read(fd, lib_buf, size) != size) {
        close(fd);
        return false;
    }
    close(fd);
    hdr = (const struct lib_header *)lib_buf;
    if (memcmp(hdr->magic, "SLVL", 4) || hdr->version != 4 || hdr->n_albums > MAX_ALBUMS) {
        hdr = NULL;
        return false;
    }
    base = (const char *)lib_buf;
    albums = (const struct lib_album *)(base + sizeof(*hdr));
    songs = (struct lib_song *)(albums + hdr->n_albums);
    artists = (const uint32_t *)(songs + hdr->n_songs);
    album_order = artists + hdr->n_artists;
    song_order = album_order + hdr->n_albums;
    playlists = (struct lib_playlist *)(song_order + hdr->n_songs);
    playlist_songs = (const uint32_t *)(playlists + hdr->n_playlists);
    strings = base + hdr->strings_off;
    fingerprint = 2166136261u;
    for (i = 0; i < (int)hdr->strings_off; i++)
        fingerprint = (fingerprint ^ (unsigned char)base[i]) * 16777619u;

    fd = open(SLEEVE_DIR "/art.bin", O_RDONLY);
    for (i = 0; i < (int)hdr->n_albums; i++) {
        long rec = ART_HEADER + (long)i * ART_REC * 2;
        if (fd < 0 || !read_at(fd, rec, thumbs[i], T32 * 2) ||
            !read_at(fd, rec + (long)(T32 + T76 + T116) * 2, blurs[i], TBLUR * 2)) {
            memset(thumbs[i], 0x31, sizeof(thumbs[i]));
            memset(blurs[i], 0x10, sizeof(blurs[i]));
        }
    }
    if (fd >= 0)
        close(fd);
    for (i = 0; i < ART_CACHE; i++)
        cache[i].album = -1;
    pl_cache[0].pl = pl_cache[1].pl = -1;
    fd = open(SLEEVE_DIR "/plart.bin", O_RDONLY);
    for (i = 0; i < (int)hdr->n_playlists; i++) {
        int a = playlists[i].art;
        if (a != NO_ART && (a >= MAX_PL_ART || fd < 0 ||
                            !read_at(fd, PL_ART_HEADER + (long)a * PL_ART_REC * 2, pl_thumbs[a], T32 * 2)))
            playlists[i].art = NO_ART;
    }
    if (fd >= 0)
        close(fd);
    replay_favorites();
    load_onthego();
    return true;
}

uint32_t lib_fingerprint(void) { return fingerprint; }
int lib_album_count(void) { return hdr ? (int)hdr->n_albums : 0; }
int lib_song_count(void) { return hdr ? (int)hdr->n_songs : 0; }
int lib_artist_count(void) { return hdr ? (int)hdr->n_artists : 0; }
const struct lib_album *lib_album(int i) { return &albums[i]; }
const struct lib_song *lib_song(int i) { return &songs[i]; }
const char *lib_str(uint32_t off) { return strings + off; }
const char *lib_artist(int i) { return strings + artists[i]; }
int lib_album_by_title(int k) { return album_order[k]; }
int lib_song_by_title(int k) { return song_order[k]; }
int lib_playlist_count(void) { return hdr ? (int)hdr->n_playlists : 0; }
const struct lib_playlist *lib_playlist(int i) { return &playlists[i]; }
int lib_playlist_song(const struct lib_playlist *p, int i) { return playlist_songs[p->first + i]; }
const px *lib_thumb(int album) { return thumbs[album]; }
const px *lib_blur(int album) { return blurs[album]; }

static struct art_slot *load_large(int album)
{
    struct art_slot *slot = &cache[0];
    long rec;
    int fd, i;
    for (i = 0; i < ART_CACHE; i++) {
        if (cache[i].album == album) {
            cache[i].used = ++use_clock;
            return &cache[i];
        }
        if (cache[i].used < slot->used)
            slot = &cache[i];
    }
    fd = open(SLEEVE_DIR "/art.bin", O_RDONLY);
    if (fd < 0)
        return NULL;
    rec = ART_HEADER + (long)album * ART_REC * 2 + T32 * 2;
    if (!read_at(fd, rec, slot->a76, T76 * 2) || !read_at(fd, rec + T76 * 2, slot->a116, T116 * 2) ||
        !read_at(fd, rec + (long)(T76 + T116 + TBLUR) * 2, slot->a152, T152 * 2)) {
        close(fd);
        return NULL;
    }
    close(fd);
    slot->album = album;
    slot->used = ++use_clock;
    return slot;
}

const px *lib_art76(int album)
{
    struct art_slot *s = load_large(album);
    return s ? s->a76 : blank76;
}

const px *lib_art116(int album)
{
    struct art_slot *s = load_large(album);
    return s ? s->a116 : blank116;
}

const px *lib_art152(int album)
{
    struct art_slot *s = load_large(album);
    return s ? s->a152 : blank152;
}

const px *lib_playlist_thumb(int pl)
{
    return pl_thumbs[playlists[pl].art];
}

/* 76 or 116 px cover for a playlist with art, read from disk into one of two slots. */
const px *lib_playlist_art(int pl, int size)
{
    int i, fd, slot = size == 76 ? 0 : 1, a = playlists[pl].art;
    long off = PL_ART_HEADER + (long)a * PL_ART_REC * 2 + T32 * 2 + (size == 76 ? 0 : T76 * 2);
    if (pl_cache[slot].pl == pl)
        return pl_cache[slot].art;
    fd = open(SLEEVE_DIR "/plart.bin", O_RDONLY);
    i = fd >= 0 && read_at(fd, off, pl_cache[slot].art, (long)size * size * 2);
    if (fd >= 0)
        close(fd);
    if (!i)
        return size == 76 ? blank76 : blank116;
    pl_cache[slot].pl = pl;
    return pl_cache[slot].art;
}
