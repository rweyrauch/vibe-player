/*
 * vibe-player
 * list/src/similar_tracks.h
 *
 * Finds tracks like a given one by comparing tags, without any AI.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef SIMILAR_TRACKS_H
#define SIMILAR_TRACKS_H

#include "metadata.h"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

// How alike two tracks are, from their genre, artist and year. 0 unless they
// share an artist or (part of) a genre: the same year alone says little.
double Similarity(const TrackMetadata &a, const TrackMetadata &b);

// Artist and title, for telling whether two tracks are the same song; empty if
// either is missing
std::string SongName(const TrackMetadata &track);

// Whether a track has a tag that Similarity can go by
bool HasTagsToCompare(const TrackMetadata &track);

// Indices of the tracks most like this one, the closest first. Leaves out the
// song itself and other copies of any song, and takes no more than max_per_artist
// by one artist. Equally close tracks come in random order, so the result
// varies. bonus, if given, is added to the score of each similar track.
std::vector<size_t> SimilarTracks(const TrackMetadata &like, const std::vector<TrackMetadata> &library,
                                  size_t max_tracks, size_t max_per_artist,
                                  const std::function<double(const TrackMetadata &)> &bonus = nullptr);

#endif // SIMILAR_TRACKS_H
