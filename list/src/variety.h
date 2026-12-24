/*
 * vibe-player
 * list/src/variety.h
 *
 * Keeps one artist from taking over a playlist, whatever chose its tracks.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef VARIETY_H
#define VARIETY_H

#include "metadata.h"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

struct VarietyRules
{
    size_t max_per_artist = 0;   // 0 for no limit
    bool spread_artists = false; // Not two tracks in a row by the same artist
};

// What two tracks by the same artist have in common. Spelling details, a "The" in
// front and guests ("feat. ...") don't count. Empty if the tags don't name an artist:
// such tracks are not taken to be by the same one.
std::string ArtistKey(const TrackMetadata &track);

// Counts tracks by artist, up to a limit
class ArtistLimit
{
public:
    explicit ArtistLimit(size_t max_per_artist) : max_(max_per_artist) {}

    // Whether there is room for this track
    bool allows(const TrackMetadata &track) const;
    void add(const TrackMetadata &track);

private:
    size_t max_; // 0 for no limit
    std::map<std::string, size_t> counts_;
};

// Leaves out the tracks of an artist after the first max_per_artist. The first `keep`
// tracks always stay, and count.
std::vector<TrackMetadata> LimitPerArtist(const std::vector<TrackMetadata> &tracks, size_t max_per_artist,
                                          size_t keep = 0);

// Moves tracks so that no two in a row are by the same artist, or as few as possible
// if there are too many by one. Otherwise keeps the order. The first `keep` tracks
// stay where they are.
std::vector<TrackMetadata> SpreadArtists(const std::vector<TrackMetadata> &tracks, size_t keep = 0);

// Whether two tracks in a row are by the same artist
bool HasArtistTwiceInARow(const std::vector<TrackMetadata> &tracks);

#endif // VARIETY_H
