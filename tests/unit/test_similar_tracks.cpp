/*
 * vibe-player
 * tests/unit/test_similar_tracks.cpp
 *
 * Finding tracks like a given one by their tags.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_keyword.h"
#include "similar_tracks.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
TrackMetadata Make(const std::string &title, std::optional<std::string> artist, std::optional<std::string> genre,
                   std::optional<int> year = std::nullopt)
{
    TrackMetadata t;
    t.filepath = "/lib/" + title + " " + artist.value_or("") + ".mp3";
    t.filename = title + ".mp3";
    t.title = title;
    t.artist = std::move(artist);
    t.genre = std::move(genre);
    t.year = year;
    return t;
}
} // namespace

TEST(Similarity, GenreArtistAndYearCount)
{
    const TrackMetadata song = Make("A", "Band", "Alternative Rock", 1994);
    const double same_genre = Similarity(song, Make("B", "Other", "alternative-rock", 1994));
    const double older = Similarity(song, Make("C", "Other", "Alternative Rock", 1988));
    const double related = Similarity(song, Make("D", "Other", "Indie Rock", 1994));
    const double same_band = Similarity(song, Make("E", "BAND", "Alternative Rock", 1994));
    EXPECT_GT(same_band, same_genre);
    EXPECT_GT(same_genre, older);
    EXPECT_GT(same_genre, related);
    EXPECT_GT(related, 0.0);
}

TEST(Similarity, SomeThingsSayNothing)
{
    const TrackMetadata song = Make("A", "Band", "Other", 1994);
    EXPECT_EQ(Similarity(song, Make("B", "Someone", "Other", 1994)), 0.0); // "Other" is not a genre
    EXPECT_EQ(Similarity(song, Make("C", "Someone", "Jazz", 1994)), 0.0);  // only the year
    EXPECT_EQ(Similarity(Make("D", std::nullopt, std::nullopt), Make("E", std::nullopt, std::nullopt)), 0.0);
    EXPECT_TRUE(HasTagsToCompare(song));
    EXPECT_FALSE(HasTagsToCompare(Make("F", std::nullopt, "Unknown", 1994)));
}

TEST(SimilarTracks, LeavesOutTheSongAndCopiesOfIt)
{
    const TrackMetadata song = Make("Tube", "Phish", "Rock", 1994);
    TrackMetadata live = song;
    live.filepath = "/lib/live/tube.mp3";
    const std::vector<TrackMetadata> library = {song, live, Make("Tela", "Phish", "Rock", 1994),
                                                Make("So What", "Miles Davis", "Jazz", 1959)};
    EXPECT_EQ(SimilarTracks(song, library, 10, 10), (std::vector<size_t>{2}));
}

TEST(SimilarTracks, MixesArtistsAndVaries)
{
    std::vector<TrackMetadata> library;
    library.reserve(200);
    for (int i = 0; i < 200; ++i)
        library.push_back(Make("Song " + std::to_string(i), "Band " + std::to_string(i % 20), "Rock", 1990));
    const TrackMetadata song = Make("New", "Band 0", "Rock", 1990);

    const std::vector<size_t> tracks = SimilarTracks(song, library, 30, 3);
    ASSERT_EQ(tracks.size(), 30U);
    std::vector<int> by_artist(20);
    for (const size_t index : tracks)
        EXPECT_LE(++by_artist[index % 20], 3);
    for (size_t i = 0; i < 3; ++i)
        EXPECT_EQ(tracks[i] % 20, 0U); // the same band is closest
    EXPECT_NE(tracks, SimilarTracks(song, library, 30, 3));
}

TEST(SimilarTracks, KeywordBackendAddsThePrompt)
{
    const std::vector<TrackMetadata> library = {
        Make("Seventies", "One", "Rock", 1975), Make("Nineties", "Two", "Rock", 1995),
        Make("Eighties", "Three", "Rock", 1985), Make("Jazz of the 80s", "Four", "Jazz", 1985)};
    const TrackMetadata song = Make("New", "Band", "Rock", 1995);
    KeywordBackend backend;
    const auto plain = backend.generate("", library, nullptr, false, &song);
    ASSERT_TRUE(plain);
    EXPECT_EQ(plain->front(), "1"); // the closest in time
    EXPECT_EQ(plain->size(), 3U);   // no jazz
    const auto eighties = backend.generate("80s", library, nullptr, false, &song);
    ASSERT_TRUE(eighties);
    EXPECT_EQ(eighties->front(), "2");
    EXPECT_EQ(eighties->size(), 3U);

    const TrackMetadata untagged = Make("X", std::nullopt, std::nullopt);
    EXPECT_FALSE(backend.generate("", library, nullptr, false, &untagged));
}
