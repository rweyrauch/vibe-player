/*
 * vibe-player
 * tests/unit/test_playlist_length.cpp
 *
 * Making a playlist as long as asked for.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_keyword.h"
#include "ai_prompt_builder.h"
#include "playlist_length.h"

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

namespace
{
constexpr int64_t kMinute = 60'000;
constexpr PlaylistLength Tracks(size_t count) { return {count, 0}; }
constexpr PlaylistLength Minutes(int64_t minutes) { return {0, minutes * kMinute}; }

TrackMetadata Make(const std::string &title, const std::string &artist, const std::string &genre, double minutes = 4)
{
    TrackMetadata t;
    t.filepath = "/lib/" + artist + "/" + title + ".mp3";
    t.filename = title + ".mp3";
    t.title = title;
    t.artist = artist;
    t.genre = genre;
    t.duration_ms = static_cast<int64_t>(minutes * kMinute);
    return t;
}

// Tracks of these playing times, in minutes
std::vector<TrackMetadata> Lasting(const std::vector<double> &minutes)
{
    std::vector<TrackMetadata> tracks;
    tracks.reserve(minutes.size());
    for (const double m : minutes)
        tracks.push_back(Make("T" + std::to_string(tracks.size()), "Band", "Rock", m));
    return tracks;
}

std::string Titles(const std::vector<TrackMetadata> &tracks)
{
    std::string titles;
    for (const TrackMetadata &track : tracks)
        titles += (titles.empty() ? "" : " ") + track.title.value_or("?");
    return titles;
}
} // namespace

TEST(PlaylistLength, ReadsTrackCounts)
{
    EXPECT_EQ(ParseTrackCount("20"), 20u);
    EXPECT_EQ(ParseTrackCount("10000"), 10000u);
    for (const char *bad : {"", "0", "-3", "10001", "20x", " 20", "2.5", "99999999999999999999"})
        EXPECT_FALSE(ParseTrackCount(bad)) << bad;
}

TEST(PlaylistLength, ReadsPlayingTimes)
{
    for (const char *text : {"90", "90m", "90min", "1h30m", "1h30", "1H30M", "0h90m"})
        EXPECT_EQ(ParsePlayingTime(text), 90 * kMinute) << text;
    EXPECT_EQ(ParsePlayingTime("2h"), 120 * kMinute);
    EXPECT_EQ(ParsePlayingTime("1000h"), 60000 * kMinute);
    for (const char *bad : {"", "0", "0h", "-5", "h", "m", "1h-5", "1:30", "1.5h", "2hm", "90 m", "1001h", "1000h1",
                            "9999999999999h", "9999999999999999999999"})
        EXPECT_FALSE(ParsePlayingTime(bad)) << bad;
}

TEST(PlaylistLength, DescribesPlayingTimes)
{
    EXPECT_EQ(DescribePlayingTime(1200), "1 s");
    EXPECT_EQ(DescribePlayingTime(42 * kMinute + 29'000), "42 min");
    EXPECT_EQ(DescribePlayingTime(59 * kMinute + 40'000), "1 h 0 min");
    EXPECT_EQ(DescribePlayingTime(125 * kMinute), "2 h 5 min");
}

TEST(PlaylistLength, AsksForSomeTracksToSpare)
{
    const std::vector<TrackMetadata> library = Lasting(std::vector<double>(1000, 4.0));
    EXPECT_EQ(TracksToAskFor(Tracks(5), library), 7u);
    EXPECT_EQ(TracksToAskFor(Tracks(100), library), 110u);
    EXPECT_EQ(TracksToAskFor(Tracks(5000), library), 500u);
    const size_t for_an_hour = TracksToAskFor(Minutes(60), library); // 15 are needed
    EXPECT_GT(for_an_hour, 15u);
    EXPECT_LT(for_an_hour, 25u);
    EXPECT_EQ(TracksToAskFor(Tracks(20), Lasting({4, 4, 4})), 3u);
    EXPECT_EQ(TracksToAskFor(Minutes(20), Lasting({0, 0, 0})), 3u); // No playing times known
}

TEST(PlaylistLength, CutsToANumberOfTracks)
{
    const auto tracks = Lasting({4, 0, 90, 4});
    EXPECT_EQ(Titles(CutToLength(tracks, Tracks(3))), "T0 T1 T2");
    EXPECT_EQ(CutToLength(tracks, Tracks(9)).size(), 4u);
    EXPECT_FALSE(IsTooShort(tracks, Tracks(4)));
    EXPECT_TRUE(IsTooShort(tracks, Tracks(5)));
}

TEST(PlaylistLength, CutsToAPlayingTime)
{
    // Stops where it is closest
    EXPECT_EQ(Titles(CutToLength(Lasting({4, 4, 4, 4}), Minutes(11))), "T0 T1 T2");
    EXPECT_EQ(Titles(CutToLength(Lasting({4, 4, 4, 4}), Minutes(9))), "T0 T1");
    // Leaves out what is much too long or unknown, and goes on after it
    EXPECT_EQ(Titles(CutToLength(Lasting({4, 70, 0, 5, 3}), Minutes(12))), "T0 T3 T4");
    // The song given with --like stays, whatever its length
    EXPECT_EQ(Titles(CutToLength(Lasting({30, 4}), Minutes(10), 1)), "T0");
    EXPECT_TRUE(CutToLength(Lasting({30, 40}), Minutes(10)).empty());
}

TEST(PlaylistLength, FillsWithSimilarTracks)
{
    std::vector<TrackMetadata> library;
    for (int i = 0; i < 40; ++i)
    {
        library.push_back(Make("R" + std::to_string(i), "Rocker " + std::to_string(i % 10), "Rock"));
        library.push_back(Make("J" + std::to_string(i), "Jazzer " + std::to_string(i % 10), "Jazz"));
    }
    const std::vector<TrackMetadata> start = {library[0], library[2]};

    const auto ten = FillToLength(start, Tracks(10), library);
    ASSERT_EQ(ten.size(), 10u);
    EXPECT_EQ(ten[0].filepath, start[0].filepath);
    EXPECT_EQ(ten[1].filepath, start[1].filepath);
    std::set<std::string> paths;
    for (const TrackMetadata &track : ten)
    {
        EXPECT_EQ(track.genre, "Rock");
        EXPECT_TRUE(paths.insert(track.filepath).second) << track.filepath;
    }

    EXPECT_EQ(PlayingTime(FillToLength(start, Minutes(60), library)), 60 * kMinute);
    // More than there is, also when that takes many by each artist
    EXPECT_EQ(FillToLength(start, Tracks(100), library).size(), 40u);
    // Nothing to do, and nothing to go by
    EXPECT_EQ(FillToLength(start, Tracks(2), library).size(), 2u);
    EXPECT_TRUE(FillToLength({}, Tracks(2), library).empty());
}

TEST(PlaylistLength, DoesNotFillWithAnotherCopyOfASong)
{
    const TrackMetadata song = Make("One", "Band", "Rock");
    TrackMetadata copy = song;
    copy.filepath = "/lib/best of/one.mp3";
    const std::vector<TrackMetadata> library = {song, copy, Make("Two", "Band", "Rock")};
    EXPECT_EQ(Titles(FillToLength({song}, Tracks(3), library)), "One Two");
}

TEST(PlaylistLength, BackendsAreAskedForTheNumberOfTracks)
{
    const std::vector<TrackMetadata> library = Lasting(std::vector<double>(80, 4.0));
    KeywordBackend keyword;
    keyword.setTrackCount(70); // more than it returns by itself
    const auto found = keyword.generate("rock", library);
    ASSERT_TRUE(found);
    EXPECT_EQ(found->size(), 70u);

    EXPECT_NE(AIPromptBuilder::toolSearchUserMessage("rock", 80, nullptr, 22).find("Choose 22 tracks"),
              std::string::npos);
    EXPECT_NE(AIPromptBuilder::toolSearchUserMessage("", 80, &library[0], 22).find("Choose 22 tracks"),
              std::string::npos);
    EXPECT_EQ(AIPromptBuilder::toolSearchUserMessage("rock", 80).find("Choose"), std::string::npos);

    std::vector<size_t> shown;
    PromptConfig config;
    config.max_tracks_in_prompt = 50;
    config.track_count = 22;
    EXPECT_NE(AIPromptBuilder::buildPrompt("rock", library, shown, config).find("Choose 22 songs"), std::string::npos);
    config.track_count = 70; // no more than are shown
    EXPECT_NE(AIPromptBuilder::buildPrompt("rock", library, shown, config).find("Choose 50 songs"), std::string::npos);
}
