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
#ifndef SLEEVE_PLAYER_H
#define SLEEVE_PLAYER_H

#include <stdbool.h>

void player_play(const int *songs, int n, int start, bool shuffle);
void player_add(const int *songs, int n, bool next);
bool player_active(void);
bool player_playing(void);
int player_song(void);
int player_next_song(void);
int player_position(void);
int player_queue_length(void);
long player_elapsed_ms(void);
long player_length_ms(void);
void player_toggle(void);
void player_next(void);
void player_prev(void);
bool player_shuffled(void);
void player_set_shuffle(bool on);
int player_repeat(void);
void player_cycle_repeat(void);
void player_save(bool queue_too);
void player_flush(void);
void player_resume_load(void);
void player_reset(void);
void player_tick(void);
void player_seek_begin(void);
void player_seek_end(long ms);

#endif
