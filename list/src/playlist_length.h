/*
 * vibe-player
 * list/src/playlist_length.h
 *
 * Makes a playlist as long as asked for, whatever chose its tracks.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYLIST_LENGTH_H
#define PLAYLIST_LENGTH_H

#include "metadata.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// How long a playlist should be: a number of tracks or a playing time. The
// other one is 0, and both are for any length.
struct PlaylistLength
{
    size_t tracks = 0;
    int64_t duration_ms = 0;

    bool empty() const { return tracks == 0 && duration_ms == 0; }
};

// Reads a number of tracks, from 1 to 10000
std::optional<size_t> ParseTrackCount(const std::string &text);

// Reads a playing time of up to 1000 hours, such as "90" or "90m" (minutes), "2h"
// or "1h30m". Returns milliseconds.
std::optional<int64_t> ParsePlayingTime(const std::string &text);

// A playing time for people to read, such as "1 h 5 min" or "42 min"
std::string DescribePlayingTime(int64_t duration_ms);

int64_t PlayingTime(const std::vector<TrackMetadata> &tracks);

// How many tracks to ask a backend for: about as many as the length needs, and
// some to spare, as the program can leave tracks out better than add them
size_t TracksToAskFor(const PlaylistLength &length, const std::vector<TrackMetadata> &library);

// Leaves out tracks that don't fit, keeping the order. For a playing time, those
// are the tracks that would take it further from the goal, and those whose
// playing time isn't known. The first `keep` tracks always stay.
std::vector<TrackMetadata> CutToLength(const std::vector<TrackMetadata> &tracks, const PlaylistLength &length,
                                       size_t keep = 0);

// Adds tracks from the library to the end of a playlist that is too short: those
// most like the ones already in it, by their tags. The result can still be too
// short, if there is nothing similar left, or only tracks over the limit per artist
// (0 for no limit).
std::vector<TrackMetadata> FillToLength(std::vector<TrackMetadata> tracks, const PlaylistLength &length,
                                        const std::vector<TrackMetadata> &library, size_t max_per_artist = 0);

// Whether a playlist is so short that FillToLength should add to it
bool IsTooShort(const std::vector<TrackMetadata> &tracks, const PlaylistLength &length);

#endif // PLAYLIST_LENGTH_H
