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
#include "file.h"
#include "misc.h"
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

struct lib_header {
    char magic[4];
    uint32_t version, n_albums, n_songs, n_artists, strings_off, strings_len, n_playlists;
};

static uint32_t lib_buf[LIB_MAX_BYTES / 4];
static const struct lib_header *hdr;
static const struct lib_album *albums;
static struct lib_song *songs;
static const uint32_t *artists, *album_order, *song_order, *playlist_songs;
static const struct lib_playlist *playlists;
static const char *strings;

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

static bool read_at(int fd, long off, void *dst, long len)
{
    return lseek(fd, off, SEEK_SET) == off && read(fd, dst, len) == len;
}

#define FAVORITES_LOG SLEEVE_DIR "/favorites.log"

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

void lib_set_starred(int song, bool on)
{
    char id[64];
    int fd;
    if (on == lib_starred(song))
        return;
    if (on)
        songs[song].flags |= SONG_STARRED;
    else
        songs[song].flags &= ~SONG_STARRED;
    song_id(song, id, sizeof(id));
    fd = open(FAVORITES_LOG, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        fdprintf(fd, "%c%s\n", on ? '+' : '-', id);
        close(fd);
    }
}

bool lib_load(void)
{
    int fd, i;
    long size;
    const char *base;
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
    if (memcmp(hdr->magic, "SLVL", 4) || hdr->version != 3 || hdr->n_albums > MAX_ALBUMS) {
        hdr = NULL;
        return false;
    }
    base = (const char *)lib_buf;
    albums = (const struct lib_album *)(base + sizeof(*hdr));
    songs = (struct lib_song *)(albums + hdr->n_albums);
    artists = (const uint32_t *)(songs + hdr->n_songs);
    album_order = artists + hdr->n_artists;
    song_order = album_order + hdr->n_albums;
    playlists = (const struct lib_playlist *)(song_order + hdr->n_songs);
    playlist_songs = (const uint32_t *)(playlists + hdr->n_playlists);
    strings = base + hdr->strings_off;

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
    replay_favorites();
    return true;
}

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
