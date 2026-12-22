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
#include "config.h"
#include "kernel.h"
#include "audio.h"
#include "playlist.h"
#include "metadata.h"
#include "sleeve/library.h"
#include "sleeve/player.h"

#define MAX_QUEUE 8192

static int queue[MAX_QUEUE];
static int q_len;

void player_play(const int *songs, int n, int start, bool shuffle)
{
    int i;
    if (n <= 0)
        return;
    if (n > MAX_QUEUE)
        n = MAX_QUEUE;
    for (i = 0; i < n; i++)
        queue[i] = songs[i];
    if (shuffle) {
        unsigned long seed = current_tick * 2654435761u;
        int first = queue[start];
        queue[start] = queue[0];
        queue[0] = first;
        for (i = n - 1; i > 1; i--) {
            int j, t;
            seed = seed * 1103515245u + 12345u;
            j = 1 + (int)((seed >> 8) % (unsigned long)i);
            t = queue[i];
            queue[i] = queue[j];
            queue[j] = t;
        }
        start = 0;
    }
    q_len = n;
    if (playlist_create(SLEEVE_DIR, NULL) < 0)
        return;
    for (i = 0; i < n; i++)
        playlist_insert_track(NULL, lib_str(lib_song(queue[i])->path), PLAYLIST_INSERT_LAST, false, false);
    playlist_sync(NULL);
    playlist_start(start, 0, 0);
}

bool player_active(void)
{
    return q_len > 0 && (audio_status() & AUDIO_STATUS_PLAY);
}

bool player_playing(void)
{
    int st = audio_status();
    return (st & AUDIO_STATUS_PLAY) && !(st & AUDIO_STATUS_PAUSE);
}

int player_position(void)
{
    int i = playlist_get_display_index() - 1;
    return q_len > 0 && i >= 0 && i < q_len ? i : -1;
}

int player_song(void)
{
    int i = player_position();
    return i < 0 ? -1 : queue[i];
}

int player_next_song(void)
{
    int i = player_position();
    return i < 0 || i + 1 >= q_len ? -1 : queue[i + 1];
}

int player_queue_length(void)
{
    return q_len;
}

long player_elapsed_ms(void)
{
    struct mp3entry *id3 = audio_current_track();
    return id3 ? (long)id3->elapsed : 0;
}

long player_length_ms(void)
{
    struct mp3entry *id3 = audio_current_track();
    return id3 ? (long)id3->length : 0;
}

void player_toggle(void)
{
    int st = audio_status();
    if (!(st & AUDIO_STATUS_PLAY))
        return;
    if (st & AUDIO_STATUS_PAUSE)
        audio_resume();
    else
        audio_pause();
}

void player_next(void)
{
    if (audio_status() & AUDIO_STATUS_PLAY)
        audio_next();
}

void player_prev(void)
{
    if (!(audio_status() & AUDIO_STATUS_PLAY))
        return;
    if (player_elapsed_ms() > 3000)
        audio_ff_rewind(0);
    else
        audio_prev();
}
