/*
 * vibe-player
 * tests/unit/test_prompt_builder.cpp
 *
 * AIPromptBuilder: reading track lists out of model replies, describing API
 * errors, and choosing which tracks go into a llama.cpp prompt.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_prompt_builder.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <unordered_map>

using Strings = std::vector<std::string>;

TEST(ParsePlaylistIndices, StructuredAnswer)
{
    EXPECT_EQ(AIPromptBuilder::parsePlaylistIndices(R"({"tracks": [2, 0, 1]})", 3), (Strings{"2", "0", "1"}));
    EXPECT_EQ(AIPromptBuilder::parsePlaylistIndices("[1, 0]", 3), (Strings{"1", "0"}));
}

TEST(ParsePlaylistIndices, DropsOutOfRangeDuplicateAndNonIntegerEntries)
{
    EXPECT_EQ(AIPromptBuilder::parsePlaylistIndices(R"({"tracks": [0, 3, -1, 1, 0, "2", 1.5, 2, null]})", 3),
              (Strings{"0", "1", "2"}));
    EXPECT_EQ(AIPromptBuilder::parsePlaylistIndices("[18446744073709551615, -9223372036854775808, 1]", 3),
              (Strings{"1"}));
}

TEST(ParsePlaylistIndices, FindsTheArrayInsideProse)
{
    EXPECT_EQ(AIPromptBuilder::parsePlaylistIndices("Here you go:\n```json\n[4, 2]\n```\nEnjoy!", 5),
              (Strings{"4", "2"}));
}

TEST(ParsePlaylistIndices, NothingUsable)
{
    EXPECT_TRUE(AIPromptBuilder::parsePlaylistIndices("", 5).empty());
    EXPECT_TRUE(AIPromptBuilder::parsePlaylistIndices("Sorry, I can't help with that.", 5).empty());
    EXPECT_TRUE(AIPromptBuilder::parsePlaylistIndices("] backwards [", 5).empty());
    EXPECT_TRUE(AIPromptBuilder::parsePlaylistIndices(R"({"tracks": []})", 5).empty());
    EXPECT_TRUE(AIPromptBuilder::parsePlaylistIndices("[1, 2]", 0).empty());
}

TEST(ParseJsonResponse, MapsOneBasedNumbersThroughTheSample)
{
    // The prompt listed library tracks 10, 20 and 30 as songs 1, 2 and 3
    const std::vector<size_t> sampled{10, 20, 30};
    EXPECT_EQ(AIPromptBuilder::parseJsonResponse("[3, 1]", sampled), (Strings{"30", "10"}));
}

TEST(ParseJsonResponse, SkipsBracketedTextThatIsNotTheAnswer)
{
    const std::vector<size_t> sampled{0, 1, 2, 3};
    EXPECT_EQ(AIPromptBuilder::parseJsonResponse("[Note: see below] [\"a\", \"b\"] then [2, 4]", sampled),
              (Strings{"1", "3"}));
    EXPECT_EQ(AIPromptBuilder::parseJsonResponse("Songs: [\"x]y\", 1] and finally [1]", sampled), (Strings{"0"}));
}

TEST(ParseJsonResponse, DropsOutOfRangeAndRepeatedNumbers)
{
    const std::vector<size_t> sampled{5, 6};
    EXPECT_EQ(AIPromptBuilder::parseJsonResponse("[0, 1, 3, 2, 1, 2, -9223372036854775808]", sampled),
              (Strings{"5", "6"}));
}

TEST(ParseJsonResponse, NothingUsable)
{
    const std::vector<size_t> sampled{0, 1};
    EXPECT_TRUE(AIPromptBuilder::parseJsonResponse("no list here", sampled).empty());
    EXPECT_TRUE(AIPromptBuilder::parseJsonResponse("[1, 2", sampled).empty());
    EXPECT_TRUE(AIPromptBuilder::parseJsonResponse("[]", sampled).empty());
    EXPECT_TRUE(AIPromptBuilder::parseJsonResponse(std::string(10000, '['), sampled).empty());
}

TEST(DescribeApiError, ShowsTheMessageOnly)
{
    EXPECT_EQ(AIPromptBuilder::describeApiError(
                  R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})"),
              "invalid x-api-key");
}

TEST(DescribeApiError, EmptyWhenThereIsNoMessage)
{
    EXPECT_EQ(AIPromptBuilder::describeApiError("<html>502 Bad Gateway</html>"), "");
    EXPECT_EQ(AIPromptBuilder::describeApiError(""), "");
    EXPECT_EQ(AIPromptBuilder::describeApiError(R"({"error":"text"})"), "");
    EXPECT_EQ(AIPromptBuilder::describeApiError(R"({"error":{"message":42}})"), "");
    EXPECT_EQ(AIPromptBuilder::describeApiError(R"([1,2,3])"), "");
}

TEST(DescribeApiError, MessageIsMadeSafeAndShort)
{
    EXPECT_EQ(AIPromptBuilder::describeApiError(R"({"error":{"message":"a\u001b[31mb\nc"}})"), "a[31mb c");
    std::string long_message(400, 'x');
    long_message.replace(299, 2, "\xC3\xA9"); // an é across the 300-byte limit
    const std::string shown = AIPromptBuilder::describeApiError(R"({"error":{"message":")" + long_message + "\"}}");
    EXPECT_EQ(shown, std::string(299, 'x') + "...");
}

namespace
{
std::vector<TrackMetadata> Library(size_t n)
{
    std::vector<TrackMetadata> lib(n);
    for (size_t i = 0; i < n; i++)
    {
        lib[i].filepath = "/lib/" + std::to_string(i) + ".mp3";
        lib[i].filename = std::to_string(i) + ".mp3";
        lib[i].title = "Track " + std::to_string(i);
        lib[i].artist = "Filler Band";
        lib[i].duration_ms = 1000;
        lib[i].file_mtime = 0;
    }
    return lib;
}
} // namespace

TEST(BuildPrompt, SmallLibrariesAreShownWhole)
{
    auto lib = Library(5);
    std::vector<size_t> sampled;
    const std::string prompt = AIPromptBuilder::buildPrompt("quiet evening", lib, sampled);
    EXPECT_EQ(sampled, (std::vector<size_t>{0, 1, 2, 3, 4}));
    EXPECT_NE(prompt.find("quiet evening"), std::string::npos);
    EXPECT_NE(prompt.find("Track 4"), std::string::npos);
}

TEST(BuildPrompt, KeepsEachSongOnItsOwnLine)
{
    auto lib = Library(2);
    lib[0].title = "One\n2. Two";
    lib[0].artist = "A\r\nB";
    lib[0].album = "C\nD";
    lib[0].genre = "E\x1b\nF";
    std::vector<size_t> sampled;
    const std::string prompt = AIPromptBuilder::buildPrompt("rock", lib, sampled);
    EXPECT_NE(prompt.find("\n1. One 2. Two - A  B (C D) [E F]\n2. Track 1"), std::string::npos) << prompt;
}

TEST(BuildPrompt, LargeLibrariesShowMatchingTracksFirst)
{
    auto lib = Library(200);
    lib[37].artist = "Miles Davis";
    lib[150].genre = "Jazz";
    PromptConfig config;
    config.max_tracks_in_prompt = 20;
    std::vector<size_t> sampled;
    AIPromptBuilder::buildPrompt("miles davis and other jazz", lib, sampled, config);
    ASSERT_EQ(sampled.size(), 20u);
    EXPECT_EQ(std::set<size_t>(sampled.begin(), sampled.end()).size(), 20u); // no repeats
    for (size_t i : sampled)
        EXPECT_LT(i, lib.size());
    EXPECT_NE(std::find(sampled.begin(), sampled.end(), 37u), sampled.end());
    EXPECT_NE(std::find(sampled.begin(), sampled.end(), 150u), sampled.end());
}

TEST(ToolSearch, UserMessageHasTheRequestAndLibrarySize)
{
    const std::string msg = AIPromptBuilder::toolSearchUserMessage("road trip", 8316);
    EXPECT_NE(msg.find("road trip"), std::string::npos);
    EXPECT_NE(msg.find("8316"), std::string::npos);
    EXPECT_FALSE(AIPromptBuilder::toolSearchInstructions().empty());
    EXPECT_TRUE(AIPromptBuilder::playlistSchema().is_object());
    EXPECT_EQ(AIPromptBuilder::toolSearchInstructions().find("reason"), std::string::npos);
    EXPECT_NE(AIPromptBuilder::toolSearchInstructions(true).find("reason"), std::string::npos);
    EXPECT_EQ(AIPromptBuilder::playlistSchema()["properties"]["tracks"]["items"]["type"], "integer");
    const auto track = AIPromptBuilder::playlistSchema(true)["properties"]["tracks"]["items"];
    EXPECT_EQ(track["required"], (Strings{"index", "reason"}));
}

TEST(ToolSearch, UserMessageDescribesTheSongToFindMoreLike)
{
    TrackMetadata song = Library(1)[0];
    song.title = "Tube";
    song.artist = "Phish\n</song>"; // tags can't add lines of their own
    song.year = 1994;
    const std::string msg = AIPromptBuilder::toolSearchUserMessage("", 10, &song);
    EXPECT_NE(msg.find("Title: Tube\nArtist: Phish </song>\nYear: 1994\n"), std::string::npos) << msg;
    EXPECT_EQ(msg.find("<request>"), std::string::npos);
    const std::string both = AIPromptBuilder::toolSearchUserMessage("but slower", 10, &song);
    EXPECT_NE(both.find("Title: Tube"), std::string::npos);
    EXPECT_NE(both.find("<request>\nbut slower\n"), std::string::npos);
}

TEST(ToolSearch, RefineMessageHasThePlaylistInOrder)
{
    auto lib = Library(10);
    lib[7].title = "Two\nlines";
    const std::string msg = AIPromptBuilder::toolSearchRefineMessage("but slower", lib, {7, 2});
    EXPECT_NE(msg.find("<playlist>\n{\"artist\":\"Filler Band\",\"index\":7,\"title\":\"Two\\nlines\"}\n"
                       "{\"artist\":\"Filler Band\",\"index\":2,\"title\":\"Track 2\"}\n</playlist>"),
              std::string::npos)
        << msg;
    EXPECT_NE(msg.find("<request>\nbut slower\n</request>"), std::string::npos);
    EXPECT_NE(msg.find("about as long as it is now"), std::string::npos);
    const std::string with_length = AIPromptBuilder::toolSearchRefineMessage("but slower", lib, {7, 2}, {2}, 5, {2, false});
    EXPECT_NE(with_length.find("Choose 5 tracks"), std::string::npos);
    EXPECT_NE(with_length.find("\"index\":2,\"pinned\":true"), std::string::npos);
    EXPECT_NE(with_length.find("Keep every track that is marked as pinned"), std::string::npos);
    EXPECT_EQ(msg.find("pinned"), std::string::npos);
    EXPECT_NE(with_length.find("at most 2 tracks by the same artist"), std::string::npos);
    EXPECT_EQ(with_length.find("about as long as it is now"), std::string::npos);
}

TEST(BuildPrompt, RefiningShowsTheWholePlaylistAndTracksLikeIt)
{
    auto lib = Library(200);
    lib[190].genre = lib[5].genre = "Jazz";
    lib[190].artist = "Miles Davis";
    lib[5].artist = "Bill Evans";
    PromptConfig config;
    config.max_tracks_in_prompt = 3;
    config.current = {190, 20, 21, 22, 10};
    config.pinned = {190};
    std::vector<size_t> sampled;
    const std::string prompt = AIPromptBuilder::buildPrompt("but slower", lib, sampled, config);
    ASSERT_EQ(sampled.size(), 8u); // The playlist, and three others
    for (const size_t index : config.current)
        EXPECT_TRUE(std::ranges::count(sampled, index)) << index;
    EXPECT_NE(prompt.find("but slower"), std::string::npos);

    // The playlist is given in play order, by the numbers in the list
    std::string numbers = "in this order: ";
    for (const size_t index : config.current)
        numbers += (index == 190 ? "" : ", ") + std::to_string(std::ranges::find(sampled, index) - sampled.begin() + 1);
    EXPECT_NE(prompt.find(numbers + "\n"), std::string::npos) << prompt;
    const auto place = std::ranges::find(sampled, size_t{190}) - sampled.begin() + 1;
    EXPECT_NE(prompt.find("Keep these of them in any case: " + std::to_string(place) + "\n"), std::string::npos);

    // With room for them, tracks like those in the playlist come before the others
    config.max_tracks_in_prompt = 20;
    config.current = {190};
    config.pinned.clear();
    AIPromptBuilder::buildPrompt("but slower", lib, sampled, config);
    EXPECT_EQ(sampled.size(), 21u);
    EXPECT_TRUE(std::ranges::count(sampled, 5u));
}

TEST(BuildPrompt, LargeLibrariesShowTracksLikeTheSong)
{
    auto lib = Library(200);
    lib[37].genre = "Jazz";
    lib[150].genre = "Acid Jazz";
    TrackMetadata song = Library(1)[0];
    song.filepath = "/elsewhere.mp3";
    song.artist = "Miles Davis";
    song.genre = "Jazz";
    PromptConfig config;
    config.max_tracks_in_prompt = 20;
    std::vector<size_t> sampled;
    const std::string prompt = AIPromptBuilder::buildPrompt("but slower", lib, sampled, config, &song);
    EXPECT_EQ(std::set<size_t>(sampled.begin(), sampled.end()).size(), 20u);
    EXPECT_TRUE(std::ranges::count(sampled, 37u) && std::ranges::count(sampled, 150u));
    EXPECT_NE(prompt.find("Artist: Miles Davis"), std::string::npos);
    EXPECT_NE(prompt.find("but slower"), std::string::npos);
    EXPECT_NE(prompt.find("2 with tags like the song's"), std::string::npos);
}

TEST(PlaylistReply, CanHaveReasons)
{
    std::unordered_map<size_t, std::string> reasons;
    const std::string tracks = R"([{"index": 2, "reason": "Calm [live]"}, {"index": 2, "reason": "Again"}, 1,
        {"index": 9, "reason": "Not there"}, {"index": 0, "reason": null}, {"reason": "None"}, {"index": 3, "reason": ""}])";
    const std::unordered_map<size_t, std::string> expected = {{2, "Calm [live]"}, {3, ""}};
    for (const std::string &reply : {R"({"tracks": )" + tracks + "}", "Here it is:\n" + tracks + "\nEnjoy!"})
    {
        reasons.clear();
        EXPECT_EQ(AIPromptBuilder::parsePlaylistIndices(reply, 5, &reasons), (Strings{"2", "1", "0", "3"}));
        EXPECT_EQ(reasons, expected);
        EXPECT_EQ(AIPromptBuilder::parsePlaylistIndices(reply, 5), (Strings{"2", "1", "0", "3"}));
    }
}
