/*
 * vibe-player
 * list/src/playlist_length.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playlist_length.h"
#include "similar_tracks.h"
#include "variety.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <set>
#include <string_view>

namespace
{
constexpr int64_t kMinuteMs = 60'000;

// Takes a whole number off the front of the text
std::optional<int64_t> TakeNumber(std::string_view &text)
{
    int64_t number = 0;
    const char *begin = text.data(); // NOLINT(bugprone-suspicious-stringview-data-usage): used with its size
    const auto [rest, error] = std::from_chars(begin, begin + text.size(), number);
    if (error != std::errc() || number < 0)
    {
        return std::nullopt;
    }
    text.remove_prefix(static_cast<size_t>(rest - begin));
    return number;
}

// The playing time in the middle of the library's, so that a few very long
// recordings don't count for much
int64_t TypicalDuration(const std::vector<TrackMetadata> &library)
{
    std::vector<int64_t> durations;
    for (const TrackMetadata &track : library)
    {
        if (track.duration_ms > 0)
        {
            durations.push_back(track.duration_ms);
        }
    }
    if (durations.empty())
    {
        return 4 * kMinuteMs;
    }
    const auto middle = durations.begin() + static_cast<std::ptrdiff_t>(durations.size() / 2);
    std::ranges::nth_element(durations, middle);
    return *middle;
}

// How far a playing time may be off before it is worth adding another track
int64_t Tolerance(const PlaylistLength &length)
{
    return std::min(kMinuteMs, length.duration_ms / 20);
}

// Whether adding this track gets the playlist closer to its length
bool Fits(const TrackMetadata &track, size_t count, int64_t playing_time, const PlaylistLength &length)
{
    if (length.duration_ms > 0)
    {
        const int64_t missing = length.duration_ms - playing_time;
        return track.duration_ms > 0 && missing > Tolerance(length) && track.duration_ms < 2 * missing;
    }
    return count < length.tracks;
}
} // namespace

std::optional<size_t> ParseTrackCount(const std::string &text)
{
    std::string_view rest = text;
    const std::optional<int64_t> count = TakeNumber(rest);
    if (!count || !rest.empty() || *count < 1 || *count > 10000)
    {
        return std::nullopt;
    }
    return static_cast<size_t>(*count);
}

std::optional<int64_t> ParsePlayingTime(const std::string &text)
{
    constexpr int64_t kMostMinutes = 60'000; // 1000 hours
    std::string_view rest = text;
    std::optional<int64_t> number = TakeNumber(rest);
    if (!number || *number > kMostMinutes)
    {
        return std::nullopt;
    }
    int64_t minutes = 0;
    if (rest.starts_with('h') || rest.starts_with('H'))
    {
        minutes = *number * 60;
        rest.remove_prefix(1);
        number = rest.empty() ? 0 : TakeNumber(rest);
        if (!number || *number > kMostMinutes)
        {
            return std::nullopt;
        }
    }
    minutes += *number;
    if (rest == "m" || rest == "M" || rest == "min")
    {
        rest = {};
    }
    if (!rest.empty() || minutes < 1 || minutes > kMostMinutes)
    {
        return std::nullopt;
    }
    return minutes * kMinuteMs;
}

std::string DescribePlayingTime(int64_t duration_ms)
{
    if (duration_ms < kMinuteMs)
    {
        return std::to_string((duration_ms + 500) / 1000) + " s";
    }
    const int64_t minutes = (duration_ms + kMinuteMs / 2) / kMinuteMs;
    const std::string rest = std::to_string(minutes % 60) + " min";
    return minutes < 60 ? rest : std::to_string(minutes / 60) + " h " + rest;
}

int64_t PlayingTime(const std::vector<TrackMetadata> &tracks)
{
    int64_t total = 0;
    for (const TrackMetadata &track : tracks)
    {
        total += std::max<int64_t>(0, track.duration_ms);
    }
    return total;
}

size_t TracksToAskFor(const PlaylistLength &length, const std::vector<TrackMetadata> &library)
{
    // A longer list is a lot to ask of a model. FillToLength adds the rest.
    constexpr size_t kMost = 500;
    size_t wanted = length.tracks + std::max<size_t>(2, length.tracks / 10);
    if (length.duration_ms > 0)
    {
        const auto needed = static_cast<size_t>(length.duration_ms / TypicalDuration(library)) + 1;
        wanted = needed + std::max<size_t>(2, needed / 4);
    }
    return std::min({wanted, library.size(), kMost});
}

std::vector<TrackMetadata> CutToLength(const std::vector<TrackMetadata> &tracks, const PlaylistLength &length,
                                       size_t keep)
{
    std::vector<TrackMetadata> result;
    int64_t playing_time = 0;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        if (i < keep || Fits(tracks[i], result.size(), playing_time, length))
        {
            result.push_back(tracks[i]);
            playing_time += tracks[i].duration_ms;
        }
    }
    return result;
}

bool IsTooShort(const std::vector<TrackMetadata> &tracks, const PlaylistLength &length)
{
    if (length.duration_ms > 0)
    {
        return length.duration_ms - PlayingTime(tracks) > Tolerance(length);
    }
    return tracks.size() < length.tracks;
}

std::vector<TrackMetadata> FillToLength(std::vector<TrackMetadata> tracks, const PlaylistLength &length,
                                        const std::vector<TrackMetadata> &library, size_t max_per_artist)
{
    if (tracks.empty() || !IsTooShort(tracks, length))
    {
        return tracks;
    }

    // Look for tracks like some of those in the playlist, spread over all of it
    constexpr size_t kMostExamples = 20;
    const size_t example_count = std::min(kMostExamples, tracks.size());
    std::vector<TrackMetadata> examples;
    examples.reserve(example_count);
    for (size_t i = 0; i < example_count; ++i)
    {
        examples.push_back(tracks[i * tracks.size() / example_count]);
    }

    ArtistLimit limit(max_per_artist);
    std::set<std::string> paths, songs;
    for (const TrackMetadata &track : tracks)
    {
        limit.add(track);
        paths.insert(track.filepath);
        songs.insert(SongName(track));
    }
    songs.erase(""); // Tracks without tags aren't all the same song

    // First with some variety, then with as many by one artist as it takes
    int64_t playing_time = PlayingTime(tracks);
    for (const size_t max_of_each : {size_t{3}, std::numeric_limits<size_t>::max()})
    {
        std::vector<std::vector<size_t>> similar;
        size_t longest = 0;
        for (const TrackMetadata &example : examples)
        {
            similar.push_back(SimilarTracks(example, library, library.size(), max_of_each));
            longest = std::max(longest, similar.back().size());
        }
        // The closest to each of the examples, then the second closest, and so on
        for (size_t rank = 0; rank < longest; ++rank)
        {
            for (const std::vector<size_t> &indices : similar)
            {
                if (rank >= indices.size())
                {
                    continue;
                }
                const TrackMetadata &track = library[indices[rank]];
                if (!Fits(track, tracks.size(), playing_time, length) || paths.contains(track.filepath) ||
                    songs.contains(SongName(track)) || !limit.allows(track))
                {
                    continue;
                }
                limit.add(track);
                paths.insert(track.filepath);
                if (const std::string song = SongName(track); !song.empty())
                {
                    songs.insert(song);
                }
                tracks.push_back(track);
                playing_time += track.duration_ms;
            }
        }
        if (!IsTooShort(tracks, length))
        {
            break;
        }
    }
    return tracks;
}
