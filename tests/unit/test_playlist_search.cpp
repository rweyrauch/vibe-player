/*
 * vibe-player
 * tests/unit/test_playlist_search.cpp
 *
 * Finding tracks in tui-player's playlist while typing.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "fold_text.h"
#include "playlist_search.h"

#include <gtest/gtest.h>

namespace
{
TrackMetadata Track(const char *artist, const char *title, const char *album, const char *filename)
{
    TrackMetadata track;
    if (*artist)
        track.artist = artist;
    if (*title)
        track.title = title;
    if (*album)
        track.album = album;
    track.filename = filename;
    return track;
}

const std::vector<TrackMetadata> &Tracks()
{
    static const std::vector<TrackMetadata> tracks = {
        Track("New Order", "Blue Monday", "Substance", "01.mp3"),
        Track("Björk", "Jóga", "Homogenic", "02.mp3"),
        Track("New Order", "True Faith", "Substance", "03.mp3"),
        Track("Radiohead", "Don’t Leave Me High", "", "04.mp3"),
        Track("", "", "", "mystery blue.ogg"),
    };
    return tracks;
}

std::vector<size_t> Find(const std::string &query)
{
    PlaylistSearch search(Tracks());
    search.type(query);
    return search.matches();
}

using Matches = std::vector<size_t>;
} // namespace

TEST(PlaylistSearch, LooksInTitleArtistAlbumAndFileName)
{
    EXPECT_EQ(Find("faith"), Matches({2}));
    EXPECT_EQ(Find("new order"), Matches({0, 2}));
    EXPECT_EQ(Find("homogenic"), Matches({1}));
    EXPECT_EQ(Find("blue"), Matches({0, 4}));
    EXPECT_EQ(Find("polka"), Matches());
}

TEST(PlaylistSearch, EveryWordMustMatchInAnyOrder)
{
    EXPECT_EQ(Find("faith order"), Matches({2}));
    EXPECT_EQ(Find("  substance   mon "), Matches({0}));
    EXPECT_EQ(Find("order polka"), Matches());
    // Not from the end of one tag into the next
    EXPECT_EQ(Find("orderblue"), Matches());
}

TEST(PlaylistSearch, IgnoresCaseAccentsAndApostrophes)
{
    EXPECT_EQ(Find("BJORK"), Matches({1}));
    EXPECT_EQ(Find("björk jóga"), Matches({1}));
    EXPECT_EQ(Find("dont"), Matches({3}));
    EXPECT_EQ(Find("don't"), Matches({3}));
    EXPECT_EQ(FoldText("ÀÉÎõü ΣΑΣ Straße"), FoldText("aeiou σας STRASSE"));
}

TEST(PlaylistSearch, AnEmptyQueryMatchesNothing)
{
    EXPECT_EQ(Find(""), Matches());
    EXPECT_EQ(Find("  "), Matches());
}

TEST(PlaylistSearch, ErasesWholeCharacters)
{
    PlaylistSearch search(Tracks());
    search.type("j");
    search.type("ó");
    EXPECT_EQ(search.query(), "jó");
    EXPECT_EQ(search.matches(), Matches({1}));
    search.erase();
    EXPECT_EQ(search.query(), "j");
    search.erase();
    search.erase();
    EXPECT_EQ(search.query(), "");
    EXPECT_TRUE(search.matches().empty());
}

TEST(PlaylistSearch, StepsThroughTheMatchesAndAround)
{
    PlaylistSearch search(Tracks());
    EXPECT_EQ(search.from(0), std::nullopt);
    EXPECT_EQ(search.before(0), std::nullopt);
    search.type("new");
    EXPECT_EQ(search.from(0), 0u);
    EXPECT_EQ(search.from(1), 2u);
    EXPECT_EQ(search.from(3), 0u);
    EXPECT_EQ(search.after(0), 2u);
    EXPECT_EQ(search.after(2), 0u);
    EXPECT_EQ(search.before(2), 0u);
    EXPECT_EQ(search.before(0), 2u);
}
