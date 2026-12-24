/*
 * vibe-player
 * tui_player/src/playlist_search.h
 *
 * Finds tracks of a playlist while the user types.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYLIST_SEARCH_H
#define PLAYLIST_SEARCH_H

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "metadata.h"

// Text without what doesn't matter in a search: case, accents and apostrophes.
// The input must be valid UTF-8.
std::string FoldText(const std::string &text);

// A track matches when each word of the query is somewhere in its artist, title,
// album or file name.
class PlaylistSearch
{
public:
    explicit PlaylistSearch(const std::vector<TrackMetadata> &tracks);

    const std::string &query() const { return query_; }
    void type(const std::string &text); // adds to the end of the query
    void erase();                       // removes its last character

    // The matching tracks in playlist order; none while the query is empty
    const std::vector<size_t> &matches() const { return matches_; }

    // The closest match from a track on, itself included, going on at the start
    // of the playlist after its end; nullopt if there are no matches
    std::optional<size_t> from(size_t track) const;
    // The same without the track itself, forwards and backwards. With only one
    // match, that is the result.
    std::optional<size_t> after(size_t track) const;
    std::optional<size_t> before(size_t track) const;

private:
    void update();

    std::vector<std::string> texts_; // what to search in, for each track
    std::string query_;
    std::vector<size_t> matches_;
};

#endif // PLAYLIST_SEARCH_H
