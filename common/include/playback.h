/*
 * vibe-player
 * common/include/playback.h
 *
 * Track changes shared by vibe-player and tui-player. Tracks that can't be
 * loaded are skipped in the direction of travel and logged, so one bad file
 * doesn't stop playback.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYBACK_H
#define PLAYBACK_H

#include <cstddef>

#include "player.h"
#include "playlist.h"

// What to do after a track: go on to the next and stop after the last one, go on
// and start again after the last one, or play the same track again
enum class RepeatMode
{
    Off,
    All,
    One
};

// Loads the playlist's current track or, if it can't be loaded, the first one
// after it that can (continuing from the first track when wrap is set). Each
// track is tried at most once. Does not start playback. Returns false if no
// track loads. If skipped is given, it is increased by the tracks passed over.
bool LoadFirstPlayable(AudioPlayer &player, Playlist &playlist, bool wrap, size_t *skipped = nullptr);

// Jumps to the track at index and plays it. If it can't be loaded, moves on by
// step (+1 or -1) to the nearest track that can, without wrapping. If none can,
// returns to the track that was loaded, at the same position and play state.
// Returns true if the track changed.
bool JumpToTrack(AudioPlayer &player, Playlist &playlist, size_t index, int step, size_t *skipped = nullptr);

// Call this often while playing. Moves on to the next track that can be loaded
// once the current one has played to its end, as repeat says. Tracks with the same audio format follow each other
// without a gap: the player goes on by itself, and this updates the playlist.
// Returns true when there is nothing left to play.
bool AdvanceIfFinished(AudioPlayer &player, Playlist &playlist, RepeatMode repeat, size_t *skipped = nullptr);

#endif // PLAYBACK_H
