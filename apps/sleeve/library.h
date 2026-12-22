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
#ifndef SLEEVE_LIBRARY_H
#define SLEEVE_LIBRARY_H

#include <stdint.h>
#include <stdbool.h>
#include "sleeve/gfx.h"

#define SLEEVE_DIR "/Sleeve"

struct lib_album {
    uint32_t title, artist;
    uint16_t year, tint;
    uint32_t first_song;
    uint16_t n_songs, artist_idx;
    uint32_t art;
};

struct lib_song {
    uint32_t title, artist, path;
    uint16_t album, duration;
    uint8_t track, disc;
    uint16_t flags;
};

#define SONG_STARRED 1

bool lib_load(void);
int lib_album_count(void);
int lib_song_count(void);
int lib_artist_count(void);
const struct lib_album *lib_album(int i);
const struct lib_song *lib_song(int i);
const char *lib_str(uint32_t off);
const char *lib_artist(int i);
int lib_album_by_title(int k);
int lib_song_by_title(int k);

bool lib_starred(int song);
void lib_set_starred(int song, bool on);

const px *lib_thumb(int album);
const px *lib_blur(int album);
const px *lib_art76(int album);
const px *lib_art116(int album);
const px *lib_art152(int album);

#endif
