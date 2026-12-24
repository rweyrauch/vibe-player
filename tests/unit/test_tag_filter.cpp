/*
 * vibe-player
 * tests/unit/test_tag_filter.cpp
 *
 * Picking tracks by genre, artist and year.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "tag_filter.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <utility>

namespace
{
TrackMetadata Make(std::optional<std::string> artist, std::optional<std::string> genre, std::optional<int> year)
{
    TrackMetadata t;
    t.artist = std::move(artist);
    t.genre = std::move(genre);
    t.year = year;
    return t;
}

bool GenreMatches(const std::string &filter, const std::string &tag)
{
    TagFilter f;
    EXPECT_TRUE(f.addGenre(filter));
    return f.accepts(Make("Someone", tag, 2000));
}

bool ArtistMatches(const std::string &filter, const std::string &tag)
{
    TagFilter f;
    EXPECT_TRUE(f.addArtist(filter));
    return f.accepts(Make(tag, "Rock", 2000));
}

bool YearMatches(const std::string &filter, int year)
{
    TagFilter f;
    EXPECT_TRUE(f.addYears(filter)) << filter;
    return f.accepts(Make("Someone", "Rock", year));
}
} // namespace

TEST(TagFilter, FindsWholeWords)
{
    EXPECT_TRUE(GenreMatches("rock", "Indie Rock"));
    EXPECT_TRUE(GenreMatches("Hip Hop", "hip-hop/rap"));
    EXPECT_FALSE(GenreMatches("rap", "Trap"));
    EXPECT_FALSE(GenreMatches("rock indie", "Indie Rock"));
    EXPECT_TRUE(ArtistMatches("beatles", "The Beatles"));
    EXPECT_FALSE(ArtistMatches("yes", "Yesterday's Children"));
}

TEST(TagFilter, SpellingDetailsDoNotMatter)
{
    EXPECT_TRUE(ArtistMatches("bjork", "Bj\xC3\xB6rk"));
    EXPECT_TRUE(ArtistMatches("BJ\xC3\x96RK", "Bjo\xCC\x88rk")); // composed and decomposed
    EXPECT_TRUE(ArtistMatches("guns n roses", "Guns N\xE2\x80\x99 Roses"));
    EXPECT_TRUE(ArtistMatches("simon and garfunkel", "Simon & Garfunkel"));
    EXPECT_TRUE(ArtistMatches("AC DC", "AC/DC"));
    EXPECT_TRUE(ArtistMatches("Earth, Wind & Fire", "Earth Wind and Fire"));
    EXPECT_TRUE(GenreMatches("r&b", "R & B"));
}

TEST(TagFilter, ReadsYears)
{
    EXPECT_TRUE(YearMatches("1985", 1985));
    EXPECT_FALSE(YearMatches("1985", 1986));
    EXPECT_TRUE(YearMatches("1980-1989", 1980) && YearMatches("1980-1989", 1989));
    EXPECT_FALSE(YearMatches("1980-1989", 1979) || YearMatches("1980-1989", 1990));
    EXPECT_TRUE(YearMatches("1980s", 1989));
    EXPECT_FALSE(YearMatches("1980s", 1990));
    EXPECT_TRUE(YearMatches("2010-", 2026));
    EXPECT_FALSE(YearMatches("2010-", 2009));
    EXPECT_TRUE(YearMatches("-1969", 1969));
    EXPECT_FALSE(YearMatches("-1969", 1970) || YearMatches("-1969", 0));
}

TEST(TagFilter, RejectsWhatItCannotRead)
{
    TagFilter f;
    for (const char *bad : {"", "-", "85", "80s", "19850", "1985s", "1989-1980", "1980-89", "1980-1985-1989", "1980 - 1989", "new"})
        EXPECT_FALSE(f.addYears(bad)) << bad;
    EXPECT_FALSE(f.addGenre(""));
    EXPECT_FALSE(f.addArtist(" ?! "));
    EXPECT_TRUE(f.empty());
}

TEST(TagFilter, CombinesFilters)
{
    TagFilter f;
    EXPECT_TRUE(f.accepts(Make(std::nullopt, std::nullopt, std::nullopt)));
    f.addGenre("jazz");
    f.addGenre("blues");
    f.addYears("1950s");
    EXPECT_FALSE(f.empty());
    const std::vector<TrackMetadata> tracks = {
        Make("A", "Jazz", 1959), Make("B", "Blues", 1951), Make("C", "Rock", 1955), Make("D", "Jazz", 1972),
        Make("E", "Jazz", std::nullopt), Make("F", std::nullopt, 1955)};
    const auto passed = f.apply(tracks);
    ASSERT_EQ(passed.size(), 2u);
    EXPECT_EQ(passed[0].artist, "A");
    EXPECT_EQ(passed[1].artist, "B");
}
