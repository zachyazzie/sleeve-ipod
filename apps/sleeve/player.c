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
#include "audio.h"
#include "playlist.h"
#include "metadata.h"
#include "settings.h"
#include "sleeve/library.h"
#include "sleeve/player.h"

#define MAX_QUEUE 8192

static int queue[MAX_QUEUE];
static int orig[MAX_QUEUE];
static int q_len;
static bool shuffled;

static void shuffle_tail(int from)
{
    static unsigned long seed;
    int i;
    seed += current_tick * 2654435761u + 1;
    for (i = q_len - 1; i > from; i--) {
        int j, t;
        seed = seed * 1103515245u + 12345u;
        j = from + (int)((seed >> 8) % (unsigned long)(i - from + 1));
        t = queue[i];
        queue[i] = queue[j];
        queue[j] = t;
    }
}

static void load_queue(int start, unsigned long elapsed)
{
    int i;
    if (playlist_create(SLEEVE_DIR, NULL) < 0)
        return;
    for (i = 0; i < q_len; i++)
        playlist_insert_track(NULL, lib_str(lib_song(queue[i])->path), PLAYLIST_INSERT_LAST, false, false);
    playlist_sync(NULL);
    playlist_start(start, elapsed, 0);
}

void player_play(const int *songs, int n, int start, bool shuffle)
{
    int i, first;
    if (n <= 0)
        return;
    if (n > MAX_QUEUE)
        n = MAX_QUEUE;
    for (i = 0; i < n; i++)
        orig[i] = queue[i] = songs[i];
    q_len = n;
    shuffled = shuffle;
    if (shuffle) {
        first = queue[start];
        queue[start] = queue[0];
        queue[0] = first;
        shuffle_tail(1);
        start = 0;
    }
    load_queue(start, 0);
}

/* Queues songs right after the playing one, or at the end; with nothing playing it plays them. */
void player_add(const int *songs, int n, bool next)
{
    int i, pos = player_position(), opos = 0;
    if (pos < 0 || !(audio_status() & AUDIO_STATUS_PLAY)) {
        player_play(songs, n, 0, false);
        return;
    }
    if (n > MAX_QUEUE - q_len)
        n = MAX_QUEUE - q_len;
    if (n <= 0)
        return;
    if (next) {
        while (opos < q_len && orig[opos] != queue[pos])
            opos++;
        memmove(&queue[pos + 1 + n], &queue[pos + 1], (q_len - pos - 1) * sizeof(int));
        memmove(&orig[opos + 1 + n], &orig[opos + 1], (q_len - opos - 1) * sizeof(int));
        memcpy(&queue[pos + 1], songs, n * sizeof(int));
        memcpy(&orig[opos + 1], songs, n * sizeof(int));
    } else {
        memcpy(&queue[q_len], songs, n * sizeof(int));
        memcpy(&orig[q_len], songs, n * sizeof(int));
    }
    q_len += n;
    playlist_batch(true);
    for (i = next ? n - 1 : 0; next ? i >= 0 : i < n; i += next ? -1 : 1)
        playlist_insert_track(NULL, lib_str(lib_song(songs[i])->path),
                              next ? PLAYLIST_INSERT_FIRST : PLAYLIST_INSERT_LAST, false, false);
    playlist_sync(NULL);
    playlist_batch(false);
}

bool player_shuffled(void)
{
    return shuffled;
}

static void keep_only_current(void)
{
    struct playlist_info *pl = playlist_get_current();
    int raw;
    for (raw = playlist_amount() - 1; raw >= 0; raw--)
        if (raw != pl->index)
            playlist_delete(NULL, raw);
}

void player_set_shuffle(bool on)
{
    int i, cur = player_song(), pos = 0;
    if (cur < 0 || on == shuffled)
        return;
    shuffled = on;
    playlist_batch(true);
    keep_only_current();
    if (on) {
        queue[0] = cur;
        for (i = 0, pos = 1; i < q_len; i++)
            if (orig[i] != cur)
                queue[pos++] = orig[i];
        shuffle_tail(1);
        for (i = 1; i < q_len; i++)
            playlist_insert_track(NULL, lib_str(lib_song(queue[i])->path), PLAYLIST_INSERT_LAST, false, false);
    } else {
        for (i = 0; i < q_len; i++) {
            queue[i] = orig[i];
            if (orig[i] == cur)
                pos = i;
        }
        for (i = pos - 1; i >= 0; i--)
            playlist_insert_track(NULL, lib_str(lib_song(queue[i])->path), PLAYLIST_PREPEND, false, false);
        for (i = pos + 1; i < q_len; i++)
            playlist_insert_track(NULL, lib_str(lib_song(queue[i])->path), PLAYLIST_INSERT_LAST, false, false);
    }
    playlist_sync(NULL);
    playlist_batch(false);
}

int player_repeat(void)
{
    int m = global_settings.repeat_mode;
    return m == REPEAT_ALL ? 1 : m == REPEAT_ONE ? 2 : 0;
}

void player_cycle_repeat(void)
{
    int m = global_settings.repeat_mode;
    global_settings.repeat_mode = m == REPEAT_OFF ? REPEAT_ALL : m == REPEAT_ALL ? REPEAT_ONE : REPEAT_OFF;
    settings_save();
    if (audio_status() & AUDIO_STATUS_PLAY)
        audio_flush_and_reload_tracks();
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
