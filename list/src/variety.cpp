/*
 * vibe-player
 * list/src/variety.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "variety.h"
#include "fold_text.h"
#include "text_util.h"

#include <algorithm>
#include <deque>
#include <set>
#include <utility>

std::string ArtistKey(const TrackMetadata &track)
{
    static const std::set<std::string> no_names = {" unknown ", " unknown artist ", " various ", " various artists "};
    std::string words = FoldWords(SanitizeUtf8(track.artist.value_or("")));
    if (no_names.contains(words))
    {
        return "";
    }
    for (const char *guests : {" feat ", " ft ", " featuring "})
    {
        const size_t start = words.find(guests);
        if (start != std::string::npos && start > 0)
        {
            words.erase(start + 1);
        }
    }
    if (words.starts_with(" the ") && words.size() > 5) // But there is a band called The The
    {
        words.erase(0, 4);
    }
    return words;
}

bool ArtistLimit::allows(const TrackMetadata &track) const
{
    if (max_ == 0)
    {
        return true;
    }
    const auto count = counts_.find(ArtistKey(track));
    return count == counts_.end() || count->second < max_;
}

void ArtistLimit::add(const TrackMetadata &track)
{
    if (max_ == 0)
    {
        return;
    }
    if (const std::string artist = ArtistKey(track); !artist.empty())
    {
        ++counts_[artist];
    }
}

std::vector<TrackMetadata> LimitPerArtist(const std::vector<TrackMetadata> &tracks, size_t max_per_artist,
                                          size_t keep)
{
    ArtistLimit limit(max_per_artist);
    std::vector<TrackMetadata> result;
    for (const TrackMetadata &track : tracks)
    {
        if (result.size() < keep || limit.allows(track))
        {
            limit.add(track);
            result.push_back(track);
        }
    }
    return result;
}

std::vector<TrackMetadata> SpreadArtists(const std::vector<TrackMetadata> &tracks, size_t keep)
{
    keep = std::min(keep, tracks.size());
    std::vector<TrackMetadata> result(tracks.begin(), tracks.begin() + static_cast<std::ptrdiff_t>(keep));
    result.reserve(tracks.size());

    // The tracks still to place, by artist. Those without one are all different.
    std::map<std::string, std::deque<size_t>> waiting;
    for (size_t i = keep; i < tracks.size(); ++i)
    {
        const std::string artist = ArtistKey(tracks[i]);
        waiting[artist.empty() ? std::to_string(i) : artist].push_back(i);
    }
    std::set<std::pair<size_t, std::string>> by_place; // of each artist's next track
    std::set<std::pair<size_t, std::string>> by_count; // of each artist's tracks
    for (const auto &[artist, places] : waiting)
    {
        by_place.emplace(places.front(), artist);
        by_count.emplace(places.size(), artist);
    }

    std::string last = keep > 0 ? ArtistKey(tracks[keep - 1]) : "";
    for (size_t left = tracks.size() - keep; left > 0; --left)
    {
        // The next track by someone else. But an artist with more than half of what is
        // left has to go now, or there won't be enough others to go in between.
        auto next = by_place.begin();
        if (next->second == last && by_place.size() > 1)
        {
            ++next;
        }
        std::string artist = next->second;
        const auto &[most, most_by] = *by_count.rbegin();
        if (2 * most > left && most_by != last)
        {
            artist = most_by;
        }

        std::deque<size_t> &places = waiting[artist];
        by_place.erase({places.front(), artist});
        by_count.erase({places.size(), artist});
        result.push_back(tracks[places.front()]);
        places.pop_front();
        if (!places.empty())
        {
            by_place.emplace(places.front(), artist);
            by_count.emplace(places.size(), artist);
        }
        last = std::move(artist);
    }
    return result;
}

bool HasArtistTwiceInARow(const std::vector<TrackMetadata> &tracks)
{
    return std::ranges::adjacent_find(tracks, [](const TrackMetadata &a, const TrackMetadata &b)
                                      {
                                          const std::string artist = ArtistKey(a);
                                          return !artist.empty() && artist == ArtistKey(b);
                                      }) != tracks.end();
}
