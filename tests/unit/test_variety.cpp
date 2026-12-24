/*
 * vibe-player
 * tests/unit/test_variety.cpp
 *
 * Limiting and spreading the tracks of an artist.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_keyword.h"
#include "ai_prompt_builder.h"
#include "playlist_length.h"
#include "variety.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <string>
#include <vector>

namespace
{
TrackMetadata By(const std::string &artist, int number = 0)
{
    TrackMetadata t;
    t.filepath = "/lib/" + artist + std::to_string(number) + ".mp3";
    t.filename = artist + std::to_string(number);
    t.title = t.filename;
    if (artist != "-")
        t.artist = artist;
    t.genre = "Rock";
    t.duration_ms = 240'000;
    return t;
}

// One track for each letter, by the artist of that name; "-" for none
std::vector<TrackMetadata> Tracks(const std::string &artists)
{
    std::vector<TrackMetadata> tracks;
    tracks.reserve(artists.size());
    for (const char c : artists)
        tracks.push_back(By(std::string(1, c), static_cast<int>(tracks.size())));
    return tracks;
}

std::string Artists(const std::vector<TrackMetadata> &tracks)
{
    std::string artists;
    for (const TrackMetadata &track : tracks)
        artists += track.artist.value_or("-");
    return artists;
}

size_t CountInARow(const std::vector<TrackMetadata> &tracks)
{
    size_t count = 0;
    for (size_t i = 1; i < tracks.size(); ++i)
        count += tracks[i].artist && tracks[i].artist == tracks[i - 1].artist ? 1 : 0;
    return count;
}
} // namespace

TEST(Variety, KnowsAnArtistByOtherSpellings)
{
    EXPECT_EQ(ArtistKey(By("The Beatles")), ArtistKey(By("beatles")));
    EXPECT_EQ(ArtistKey(By("Santana feat. Rob Thomas")), ArtistKey(By("Santana")));
    EXPECT_EQ(ArtistKey(By("Santana (ft. Rob Thomas)")), ArtistKey(By("SANTANA")));
    EXPECT_EQ(ArtistKey(By("Bj\xC3\xB6rk")), ArtistKey(By("Bjork")));
    EXPECT_NE(ArtistKey(By("Low")), ArtistKey(By("Lowgold")));
    EXPECT_FALSE(ArtistKey(By("The The")).empty());
    EXPECT_FALSE(ArtistKey(By("The")).empty());
    EXPECT_NE(ArtistKey(By("The The")), ArtistKey(By("Beatles")));
    for (const char *none : {"-", "Various Artists", "unknown artist", "?"})
        EXPECT_EQ(ArtistKey(By(none)), "") << none;
}

TEST(Variety, LimitsTracksPerArtist)
{
    EXPECT_EQ(Artists(LimitPerArtist(Tracks("AABACBBA"), 2)), "AABCB");
    EXPECT_EQ(Artists(LimitPerArtist(Tracks("AABA"), 0)), "AABA"); // no limit
    EXPECT_EQ(Artists(LimitPerArtist(Tracks("AAABBA"), 1, 3)), "AAAB"); // the first three stay
    EXPECT_EQ(Artists(LimitPerArtist(Tracks("---A-A"), 1)), "---A-");
}

TEST(Variety, SpreadsArtistsWithFewChanges)
{
    EXPECT_EQ(Artists(SpreadArtists(Tracks("ABCAB"))), "ABCAB");
    EXPECT_EQ(Artists(SpreadArtists(Tracks("AABC"))), "ABAC");
    EXPECT_EQ(Artists(SpreadArtists(Tracks("BCAAA"))), "ABACA"); // A has to go first
    EXPECT_EQ(Artists(SpreadArtists(Tracks("--AA-"))), "--A-A");
    EXPECT_EQ(Artists(SpreadArtists(Tracks("ABAB"), 1)), "ABAB");
    EXPECT_EQ(Artists(SpreadArtists(Tracks("CAAB"), 1)), "CABA");
    EXPECT_EQ(Artists(SpreadArtists(Tracks("AACB"), 2)), "AACB"); // the first two stay
    EXPECT_TRUE(SpreadArtists({}).empty());
    EXPECT_EQ(Artists(SpreadArtists(Tracks("A"), 5)), "A");
    // The tracks of an artist keep their order
    const auto spread = SpreadArtists(Tracks("AAABBC"));
    std::vector<std::string> of_a;
    for (const TrackMetadata &track : spread)
        if (track.artist == "A")
            of_a.push_back(track.filename);
    EXPECT_EQ(of_a, (std::vector<std::string>{"A0", "A1", "A2"}));
}

TEST(Variety, SpreadsAsWellAsPossible)
{
    std::mt19937 random(1);
    for (int round = 0; round < 500; ++round)
    {
        std::string artists;
        const size_t size = 1 + random() % 12;
        for (size_t i = 0; i < size; ++i)
            artists += "AAABCD"[random() % 6];
        SCOPED_TRACE(artists);
        const auto spread = SpreadArtists(Tracks(artists));
        std::string sorted = Artists(spread), original = artists;
        std::ranges::sort(sorted);
        std::ranges::sort(original);
        ASSERT_EQ(sorted, original);
        // Each track by someone else can separate two by the most frequent artist
        size_t most = 0;
        for (const char c : {'A', 'B', 'C', 'D'})
            most = std::max(most, static_cast<size_t>(std::ranges::count(artists, c)));
        const size_t others = size - most;
        ASSERT_EQ(CountInARow(spread), most > others + 1 ? most - others - 1 : 0);
        ASSERT_EQ(HasArtistTwiceInARow(spread), most > others + 1);
    }
}

TEST(Variety, FillingKeepsToTheLimit)
{
    const auto library = Tracks("AAAAAABBBBBBCCCCCC");
    const std::vector<TrackMetadata> start = {library[0], library[1], library[6]};
    const auto filled = FillToLength(start, {20, 0}, library, 4);
    const std::string artists = Artists(filled);
    for (const char c : {'A', 'B', 'C'})
        EXPECT_EQ(std::ranges::count(artists, c), 4) << artists;
}

TEST(Variety, BackendsAreToldTheRules)
{
    // The best matches of the keyword backend are all by A, but there is enough by others
    std::vector<TrackMetadata> library;
    library.reserve(110);
    for (int i = 0; i < 100; ++i)
        library.push_back(By("Rock A", i));
    for (int i = 0; i < 10; ++i)
        library.push_back(By(std::string(1, static_cast<char>('B' + i)), i));
    KeywordBackend keyword;
    keyword.setVariety({3, false});
    const auto found = keyword.generate("rock", library);
    ASSERT_TRUE(found);
    EXPECT_EQ(found->size(), 13u);

    const std::string message = AIPromptBuilder::toolSearchUserMessage("rock", 80, nullptr, 0, {3, true});
    EXPECT_NE(message.find("at most 3 tracks by the same artist"), std::string::npos) << message;
    EXPECT_NE(message.find("two tracks in a row"), std::string::npos) << message;
    EXPECT_NE(AIPromptBuilder::toolSearchUserMessage("rock", 80, nullptr, 0, {1, false}).find("at most 1 track by"),
              std::string::npos);

    PromptConfig config;
    config.variety = {3, true};
    std::vector<size_t> shown;
    const std::string prompt = AIPromptBuilder::buildPrompt("rock", library, shown, config);
    EXPECT_NE(prompt.find("at most 3 songs by the same artist"), std::string::npos);
    EXPECT_NE(prompt.find("two songs in a row"), std::string::npos);
    EXPECT_EQ(prompt.find("3-4 consecutive"), std::string::npos); // that would say something else
}
