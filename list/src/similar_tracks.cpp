/*
 * vibe-player
 * list/src/similar_tracks.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "similar_tracks.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace
{
    // Lower case, with single spaces for punctuation, so that "Hip-Hop" and
    // "hip hop" are equal. Bytes of non-ASCII characters are kept.
    std::string Normalize(const std::optional<std::string> &text)
    {
        std::string out;
        for (const char ch : text.value_or(""))
        {
            const auto c = static_cast<unsigned char>(ch);
            if (c >= 0x80 || std::isalnum(c))
            {
                out += static_cast<char>(c >= 0x80 ? c : std::tolower(c));
            }
            else if (!out.empty() && out.back() != ' ')
            {
                out += ' ';
            }
        }
        if (out.ends_with(' '))
        {
            out.pop_back();
        }
        return out;
    }

    // The genre, or nothing if the tag doesn't name one
    std::string Genre(const TrackMetadata &track)
    {
        static const std::set<std::string> meaningless = {"other", "unknown", "misc", "miscellaneous", "genre", "none"};
        std::string genre = Normalize(track.genre);
        return meaningless.contains(genre) ? "" : genre;
    }

    std::set<std::string> GenreWords(const std::string &genre)
    {
        std::set<std::string> words;
        std::istringstream in(genre);
        for (std::string word; in >> word;)
        {
            if (word.size() > 1 && word != "and" && word != "music")
            {
                words.insert(word);
            }
        }
        return words;
    }

    // Artist and title; empty if either is missing
    std::string SongName(const TrackMetadata &track)
    {
        const std::string artist = Normalize(track.artist);
        const std::string title = Normalize(track.title);
        return artist.empty() || title.empty() ? "" : artist + "\n" + title;
    }
} // namespace

bool HasTagsToCompare(const TrackMetadata &track)
{
    return !Normalize(track.artist).empty() || !Genre(track).empty();
}

double Similarity(const TrackMetadata &a, const TrackMetadata &b)
{
    double score = 0.0;

    const std::string genre = Genre(a);
    const std::string other_genre = Genre(b);
    if (!genre.empty() && genre == other_genre)
    {
        score += 4.0;
    }
    else
    {
        // "Alternative Rock" and "Indie Rock" have something in common
        const std::set<std::string> words = GenreWords(genre);
        if (std::ranges::any_of(GenreWords(other_genre), [&](const std::string &w) { return words.contains(w); }))
        {
            score += 2.0;
        }
    }

    const std::string artist = Normalize(a.artist);
    if (!artist.empty() && artist == Normalize(b.artist))
    {
        score += 3.0;
    }

    if (score > 0.0 && a.year && b.year)
    {
        // From 2 points for the same year down to none ten years apart
        score += std::max(0.0, 2.0 - 0.2 * std::abs(static_cast<double>(*a.year) - *b.year));
    }
    return score;
}

std::vector<size_t> SimilarTracks(const TrackMetadata &like, const std::vector<TrackMetadata> &library,
                                  size_t max_tracks, size_t max_per_artist,
                                  const std::function<double(const TrackMetadata &)> &bonus)
{
    std::vector<size_t> indices(library.size());
    std::iota(indices.begin(), indices.end(), size_t{0});
    std::mt19937 random(std::random_device{}());
    std::ranges::shuffle(indices, random);

    std::vector<std::pair<double, size_t>> scored;
    for (const size_t index : indices)
    {
        const TrackMetadata &track = library[index];
        double score = track.filepath == like.filepath ? 0.0 : Similarity(like, track);
        if (score > 0.0)
        {
            score += bonus ? bonus(track) : 0.0;
            scored.emplace_back(score, index);
        }
    }
    std::ranges::stable_sort(scored, [](const auto &a, const auto &b) { return a.first > b.first; });

    std::vector<size_t> result;
    std::map<std::string, size_t> by_artist;
    std::set<std::string> songs = {SongName(like)};
    for (const auto &[score, index] : scored)
    {
        if (result.size() >= max_tracks)
        {
            break;
        }
        const std::string artist = Normalize(library[index].artist);
        const std::string song = SongName(library[index]);
        if ((!artist.empty() && by_artist[artist] >= max_per_artist) || (!song.empty() && songs.contains(song)))
        {
            continue;
        }
        ++by_artist[artist];
        songs.insert(song);
        result.push_back(index);
    }
    return result;
}
