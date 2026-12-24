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
#include "file.h"
#include "ata_idle_notify.h"
#include "sleeve/library.h"
#include "sleeve/player.h"

#define MAX_QUEUE 8192

static int queue[MAX_QUEUE];
static int orig[MAX_QUEUE];
static int q_len;
static bool shuffled;

#define RESUME_FILE SLEEVE_DIR "/resume.bin"
#define START_GRACE (2 * HZ)

struct resume_head {
    char magic[4];
    uint32_t fingerprint, q_len, elapsed, shuffled;
    int32_t pos;
};

static bool pending;
static int resume_pos;
static long resume_elapsed, started_tick;
static struct resume_head snap;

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
    pending = false;
    started_tick = current_tick;
}

static void write_resume(bool with_queue)
{
    int fd;
    if (snap.q_len == 0) {
        remove(RESUME_FILE);
        return;
    }
    fd = open(RESUME_FILE, O_WRONLY | O_CREAT | (with_queue ? O_TRUNC : 0), 0666);
    if (fd < 0)
        return;
    write(fd, &snap, sizeof(snap));
    if (with_queue) {
        write(fd, queue, snap.q_len * sizeof(int));
        write(fd, orig, snap.q_len * sizeof(int));
    }
    close(fd);
}


static void take_snapshot(void)
{
    memcpy(snap.magic, "SLVR", 4);
    snap.fingerprint = lib_fingerprint();
    snap.q_len = q_len;
    snap.pos = player_position();
    snap.elapsed = player_elapsed_ms();
    snap.shuffled = shuffled;
}

static bool queue_dirty;

static void flush_resume(void)
{
    take_snapshot();
    write_resume(queue_dirty);
    queue_dirty = false;
}

/* Saved once the disk next spins up for another reason, so a click never waits for the hard drive. */
void player_save(bool queue_too)
{
    queue_dirty |= queue_too;
    register_storage_idle_func(flush_resume);
}

void player_flush(void)
{
    unregister_storage_idle_func(flush_resume, false);
    flush_resume();
}

void player_resume_load(void)
{
    struct resume_head h;
    int fd = open(RESUME_FILE, O_RDONLY), i;
    bool ok;
    q_len = 0;
    pending = false;
    if (fd < 0)
        return;
    ok = read(fd, &h, sizeof(h)) == sizeof(h) && !memcmp(h.magic, "SLVR", 4) && h.fingerprint == lib_fingerprint()
      && h.q_len > 0 && h.q_len <= MAX_QUEUE && h.pos >= 0 && h.pos < (int32_t)h.q_len
      && read(fd, queue, h.q_len * sizeof(int)) == (ssize_t)(h.q_len * sizeof(int))
      && read(fd, orig, h.q_len * sizeof(int)) == (ssize_t)(h.q_len * sizeof(int));
    close(fd);
    for (i = 0; ok && i < (int)h.q_len; i++)
        ok = queue[i] >= 0 && queue[i] < lib_song_count() && orig[i] >= 0 && orig[i] < lib_song_count();
    if (!ok)
        return;
    q_len = h.q_len;
    shuffled = h.shuffled != 0;
    resume_pos = h.pos;
    resume_elapsed = h.elapsed;
    pending = true;
}

void player_reset(void)
{
    q_len = 0;
    pending = false;
}

/* Saves the position on track changes and every half minute, and forgets the queue once playback ends. */
void player_tick(void)
{
    static long last_save;
    static int last_pos = -1;
    int pos;
    if (q_len == 0 || pending)
        return;
    if (!(audio_status() & AUDIO_STATUS_PLAY)) {
        if (TIME_AFTER(current_tick, started_tick + START_GRACE)) {
            q_len = 0;
            player_save(false);
        }
        return;
    }
    pos = player_position();
    if (pos != last_pos || TIME_AFTER(current_tick, last_save + 30 * HZ)) {
        last_pos = pos;
        last_save = current_tick;
        player_save(false);
    }
}

void player_seek_begin(void)
{
    if (!pending && (audio_status() & AUDIO_STATUS_PLAY))
        audio_pre_ff_rewind();
}

void player_seek_end(long ms)
{
    if (pending)
        resume_elapsed = ms;
    else if (audio_status() & AUDIO_STATUS_PLAY)
        audio_ff_rewind(ms);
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
    player_save(true);
}

/* Queues songs right after the playing one, or at the end; with nothing playing it plays them. */
void player_add(const int *songs, int n, bool next)
{
    int i, pos = player_position(), opos = 0;
    if (pos < 0 || (!pending && !(audio_status() & AUDIO_STATUS_PLAY))) {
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
    if (pending) {
        player_save(true);
        return;
    }
    playlist_batch(true);
    for (i = next ? n - 1 : 0; next ? i >= 0 : i < n; i += next ? -1 : 1)
        playlist_insert_track(NULL, lib_str(lib_song(songs[i])->path),
                              next ? PLAYLIST_INSERT_FIRST : PLAYLIST_INSERT_LAST, false, false);
    playlist_sync(NULL);
    playlist_batch(false);
    player_save(true);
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
    if (pending) {
        if (on) {
            queue[0] = cur;
            for (i = 0, pos = 1; i < q_len; i++)
                if (orig[i] != cur)
                    queue[pos++] = orig[i];
            shuffle_tail(1);
            resume_pos = 0;
        } else {
            for (i = 0; i < q_len; i++) {
                queue[i] = orig[i];
                if (orig[i] == cur)
                    resume_pos = i;
            }
        }
        player_save(true);
        return;
    }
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
    player_save(true);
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
    return q_len > 0 && (pending || (audio_status() & AUDIO_STATUS_PLAY));
}

bool player_playing(void)
{
    int st = audio_status();
    return !pending && (st & AUDIO_STATUS_PLAY) && !(st & AUDIO_STATUS_PAUSE);
}

int player_position(void)
{
    int i;
    if (pending)
        return resume_pos;
    i = playlist_get_display_index() - 1;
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
    struct mp3entry *id3;
    if (pending)
        return resume_elapsed;
    id3 = audio_current_track();
    return id3 ? (long)id3->elapsed : 0;
}

long player_length_ms(void)
{
    struct mp3entry *id3;
    if (pending)
        return q_len ? lib_song(queue[resume_pos])->duration * 1000L : 0;
    id3 = audio_current_track();
    return id3 ? (long)id3->length : 0;
}

void player_toggle(void)
{
    int st = audio_status();
    if (pending) {
        load_queue(resume_pos, resume_elapsed);
        return;
    }
    if (!(st & AUDIO_STATUS_PLAY))
        return;
    if (st & AUDIO_STATUS_PAUSE)
        audio_resume();
    else {
        audio_pause();
        player_save(false);
    }
}

void player_next(void)
{
    if (pending) {
        if (resume_pos + 1 < q_len) {
            resume_pos++;
            resume_elapsed = 0;
        }
        return;
    }
    if (audio_status() & AUDIO_STATUS_PLAY)
        audio_next();
}

void player_prev(void)
{
    if (pending) {
        if (resume_elapsed <= 3000 && resume_pos > 0)
            resume_pos--;
        resume_elapsed = 0;
        return;
    }
    if (!(audio_status() & AUDIO_STATUS_PLAY))
        return;
    if (player_elapsed_ms() > 3000)
        audio_ff_rewind(0);
    else
        audio_prev();
}
