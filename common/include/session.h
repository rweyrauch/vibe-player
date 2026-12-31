/*
 * vibe-player
 * common/include/session.h
 *
 * Remembers what was playing when a player quits, so that either player can go
 * on from there. There is one session, shared by vibe-player and tui-player.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef SESSION_H
#define SESSION_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "playback.h"
#include "player.h"
#include "playlist.h"

struct Session
{
    std::string source;             // the playlist file's full path; empty if it is in none, as from stdin
    std::vector<std::string> paths; // the tracks
    size_t index = 0;               // of the current track
    int64_t position_ms = 0;        // in that track
    RepeatMode repeat = RepeatMode::Off;
    std::vector<size_t> order;      // the play order when shuffled, otherwise empty

    // Such as "road-trip.m3u, track 3 of 12 at 1:23"
    std::string description() const;
};

// ~/.local/state/vibe-player/session
std::string SessionPath();

// The saved session, or nothing if there is none or it can't be read
std::optional<Session> LoadSession();

// Replaces the saved session. Problems are logged; returns false if there were any.
bool SaveSession(const Session &session);
void ClearSession();

// What is playing now, to be saved
Session CurrentSession(const std::string &source, const Playlist &playlist, const AudioPlayer &player,
                       RepeatMode repeat);

// Fits a session to a playlist that may have changed since: goes to the track it
// was on, and restores the play order if the tracks are still the same. Returns
// false, changing nothing, if the session was of another playlist.
bool MatchSession(const Session &session, const std::string &source, Playlist &playlist);

// Picks the session to go on with when the user named nothing to play: the saved
// one with --resume (resume), or if the user says yes when asked. Asks only if
// may_ask is set and there is a terminal. Otherwise explains what is missing on
// stderr and returns nothing.
std::optional<Session> ChooseSession(bool resume, bool may_ask);

#endif // SESSION_H
