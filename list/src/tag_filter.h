/*
 * vibe-player
 * list/src/tag_filter.h
 *
 * Picks tracks by their genre, artist and year tags.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TAG_FILTER_H
#define TAG_FILTER_H

#include "metadata.h"

#include <string>
#include <vector>

// A track passes when each kind of filter that was added accepts it. With several
// of one kind, one of them has to. Tracks without the tag don't pass.
class TagFilter
{
public:
    // The words have to be in the tag, whole and in this order: "rock" accepts
    // "Indie Rock" and "beatles" "The Beatles". Case, accents and punctuation don't
    // matter. These return false for text without any letters or digits.
    bool addGenre(const std::string &genre);
    bool addArtist(const std::string &artist);

    // A year (1985), a range (1980-1989, 1980- or -1989) or a decade (1980s).
    // Returns false if it isn't one of these.
    bool addYears(const std::string &years);

    bool empty() const { return genres_.empty() && artists_.empty() && years_.empty(); }
    bool accepts(const TrackMetadata &track) const;
    std::vector<TrackMetadata> apply(const std::vector<TrackMetadata> &tracks) const;

private:
    struct YearRange
    {
        int first = 0;
        int last = 0;
    };

    std::vector<std::string> genres_;
    std::vector<std::string> artists_;
    std::vector<YearRange> years_;
};

#endif // TAG_FILTER_H
