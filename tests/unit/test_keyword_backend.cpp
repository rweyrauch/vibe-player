/*
 * vibe-player
 * tests/unit/test_keyword_backend.cpp
 *
 * KeywordBackend: offline playlists from words in the prompt.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_keyword.h"

#include <gtest/gtest.h>

#include <utility>

using Strings = std::vector<std::string>;

namespace
{
TrackMetadata Make(const std::string &title, std::optional<std::string> artist, std::optional<std::string> genre,
                   std::optional<int> year)
{
    TrackMetadata t;
    t.filepath = "/lib/" + title + ".mp3";
    t.filename = title + ".mp3";
    t.title = title;
    t.artist = std::move(artist);
    t.genre = std::move(genre);
    t.year = year;
    t.duration_ms = 1000;
    t.file_mtime = 0;
    return t;
}

const std::vector<TrackMetadata> &Lib()
{
    static const std::vector<TrackMetadata> lib = {
        Make("So What", "Miles Davis", "Jazz", 1959),                       // 0
        Make("Walk on the Wild Side", "Lou Reed", "Rock", 1972),            // 1
        Make("Romeo Had Juliette", "Lou Reed", "Rock", 1989),               // 2
        Make("J\xC3\xB3ga", "Bj\xC3\xB6rk", "Electronic", 1997),            // 3
        Make("Take Five", "Dave Brubeck", "Jazz", 1959),                    // 4
        Make("Rock Lobster", "The B-52's", "New Wave", 1978),               // 5
        Make("Bad Guy", "Billie Eilish", "Pop", 2019),                      // 6
        Make("Hyperballad", "Bj\xC3\xB6rk", "Electronic", 1996),            // 7
        Make("Untitled", std::nullopt, std::nullopt, std::nullopt),         // 8
        Make("Park Life", "Blur", "Britpop", 1994),                         // 9
    };
    return lib;
}

Strings Generate(const std::string &prompt, size_t max_results = 50)
{
    KeywordBackend backend;
    backend.setMaxResults(max_results);
    auto result = backend.generate(prompt, Lib());
    return result ? *result : Strings{};
}
} // namespace

TEST(KeywordBackend, ArtistMatchesRankFirst)
{
    // "lou reed" matches the artist (5 points a word); "rock" is in the genre
    // of tracks 1 and 2 and in the title of track 5
    const Strings r = Generate("lou reed rock");
    ASSERT_GE(r.size(), 3u);
    EXPECT_EQ(Strings(r.begin(), r.begin() + 2), (Strings{"1", "2"}));
    EXPECT_EQ(r[2], "5");
}

TEST(KeywordBackend, GenreMatches)
{
    EXPECT_EQ(Generate("some jazz please"), (Strings{"0", "4"}));
}

TEST(KeywordBackend, DecadesAndEras)
{
    EXPECT_EQ(Generate("70s"), (Strings{"1", "5"}));
    const Strings recent = Generate("recent");
    EXPECT_EQ(recent, (Strings{"6"}));
    const Strings classic = Generate("classic");
    EXPECT_EQ(classic.size(), 5u); // everything up to 1990 with a year
}

TEST(KeywordBackend, DecadesWithTheCentury)
{
    EXPECT_EQ(Generate("1970s"), (Strings{"1", "5"}));
    EXPECT_EQ(Generate("rock from the 1970s").front(), "1"); // genre and decade
    EXPECT_TRUE(Generate("1870s").empty());
}

TEST(KeywordBackend, FillerWordsDoNotMatch)
{
    // "me" is also in "Romeo Had Juliette"
    EXPECT_EQ(Generate("play me some jazz"), (Strings{"0", "4"}));
    // Unless there is nothing else in the prompt
    EXPECT_EQ(Generate("play all"), (Strings{"7"})); // "Hyperballad"
}

TEST(KeywordBackend, TwoLetterWordsMatchWholeWordsOnly)
{
    EXPECT_EQ(Generate("on it wild ro"), (Strings{"1"})); // not "Romeo" or "Rock"
}

TEST(KeywordBackend, NonAsciiNamesMatchWhole)
{
    // "björk" must match Björk's tracks only, not be split into "bj" and "rk"
    // (which would also match "Park Life")
    EXPECT_EQ(Generate("bj\xC3\xB6rk"), (Strings{"3", "7"}));
    EXPECT_EQ(Generate("Bj\xC3\xB6rk"), (Strings{"3", "7"}));
}

TEST(KeywordBackend, TiesKeepLibraryOrder)
{
    // Every Electronic track scores the same; they come back in library order
    EXPECT_EQ(Generate("electronic"), (Strings{"3", "7"}));
}

TEST(KeywordBackend, MaxResults)
{
    EXPECT_EQ(Generate("jazz rock", 2).size(), 2u);
}

TEST(KeywordBackend, NoKeywordsOrNoMatches)
{
    EXPECT_TRUE(Generate("").empty());
    EXPECT_TRUE(Generate("the a an of").empty());   // only stop words
    EXPECT_TRUE(Generate("polka").empty());          // nothing matches
    KeywordBackend backend;
    EXPECT_FALSE(backend.generate("jazz", {}));      // empty library
}
