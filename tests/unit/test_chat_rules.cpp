/*
 * vibe-player
 * tests/unit/test_chat_rules.cpp
 *
 * The options that commands in the chat change.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "chat_rules.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using Strings = std::vector<std::string>;

TEST(ChatRules, SetsAndRemovesRules)
{
    ChatRules rules;
    std::string problem;
    EXPECT_TRUE(rules.describe().empty());
    EXPECT_TRUE(rules.set("tracks", "20", problem));
    EXPECT_TRUE(rules.set("duration", "1h30m", problem)); // instead of the number
    EXPECT_TRUE(rules.set("max-per-artist", "2", problem));
    EXPECT_TRUE(rules.set("spread-artists", "", problem));
    EXPECT_TRUE(rules.set("genre", "rock; hip hop ;", problem));
    EXPECT_TRUE(rules.set("artist", "Earth, Wind & Fire", problem));
    EXPECT_TRUE(rules.set("year", "1980s;2010-", problem));
    EXPECT_EQ(rules.describe(), (Strings{"1 h 30 min", "at most 2 per artist", "artists apart", "genre: rock or hip hop",
                                         "artist: Earth, Wind & Fire", "year: 1980s or 2010-"}));
    for (const char *name : {"duration", "max-per-artist", "spread-artists", "genre", "artist", "year", "tracks"})
    {
        EXPECT_TRUE(ChatRules::exists(name));
        EXPECT_TRUE(rules.set(name, "off", problem)) << name;
    }
    EXPECT_TRUE(rules.describe().empty());
    EXPECT_TRUE(rules.filter().empty());
    EXPECT_FALSE(ChatRules::exists("shuffle"));
    EXPECT_EQ(problem, "");
}

TEST(ChatRules, KeepsTheOldValueWhenANewOneMakesNoSense)
{
    ChatRules rules;
    std::string problem;
    ASSERT_TRUE(rules.set("tracks", "20", problem));
    ASSERT_TRUE(rules.set("genre", "rock", problem));
    for (const auto &[name, value] : std::vector<std::pair<std::string, std::string>>{
             {"tracks", "many"}, {"tracks", ""}, {"duration", "0"}, {"max-per-artist", "-1"}, {"spread-artists", "maybe"},
             {"genre", ""}, {"genre", "jazz; !!"}, {"artist", ";"}, {"year", "soon"}})
    {
        problem.clear();
        EXPECT_FALSE(rules.set(name, value, problem)) << name << " " << value;
        EXPECT_NE(problem, "") << name << " " << value;
    }
    EXPECT_EQ(rules.describe(), (Strings{"20 tracks", "genre: rock"}));
}

TEST(ChatRules, FiltersTracks)
{
    ChatRules rules;
    std::string problem;
    ASSERT_TRUE(rules.set("genre", "rock; jazz", problem));
    ASSERT_TRUE(rules.set("year", "1980s", problem));
    TrackMetadata track;
    track.genre = "Acid Jazz";
    track.year = 1985;
    EXPECT_TRUE(rules.filter().accepts(track));
    track.year = 1995;
    EXPECT_FALSE(rules.filter().accepts(track));
}
