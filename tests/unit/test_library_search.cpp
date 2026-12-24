/*
 * vibe-player
 * tests/unit/test_library_search.cpp
 *
 * LibrarySearch: the searches the Claude and ChatGPT backends run as tools.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "library_search.h"

#include <gtest/gtest.h>

#include <utility>

namespace
{
TrackMetadata Make(const std::string &title, std::optional<std::string> artist, std::optional<std::string> album,
                   std::optional<std::string> genre, std::optional<int> year)
{
    TrackMetadata t;
    t.filepath = "/lib/" + title + ".mp3";
    t.filename = title + ".mp3";
    t.title = title;
    t.artist = std::move(artist);
    t.album = std::move(album);
    t.genre = std::move(genre);
    t.year = year;
    t.duration_ms = 1000;
    t.file_mtime = 0;
    return t;
}

const std::vector<TrackMetadata> &Lib()
{
    static const std::vector<TrackMetadata> lib = {
        Make("So What", "Miles Davis", "Kind of Blue", "Jazz", 1959),
        Make("Walk on the Wild Side", "Lou Reed", "Transformer", "Rock", 1972),
        Make("Romeo Had Juliette", "Lou Reed", "New York", "Rock", 1989),
        Make("J\xC3\xB3ga", "Bj\xC3\xB6rk", "Homogenic", "Electronic", 1997),
        Make("Untitled", std::nullopt, std::nullopt, std::nullopt, std::nullopt),
    };
    return lib;
}
} // namespace

TEST(LibrarySearch, ArtistIsCaseInsensitiveAndPartial)
{
    LibrarySearch s(Lib());
    EXPECT_EQ(s.searchByArtist("lou reed").track_indices, (std::vector<size_t>{1, 2}));
    EXPECT_EQ(s.searchByArtist("REED").track_indices, (std::vector<size_t>{1, 2}));
    EXPECT_EQ(s.searchByArtist("Bj\xC3\xB6rk").track_indices, (std::vector<size_t>{3}));
    EXPECT_TRUE(s.searchByArtist("nobody").track_indices.empty());
}

TEST(LibrarySearch, GenreAlbumTitleAndYear)
{
    LibrarySearch s(Lib());
    EXPECT_EQ(s.searchByGenre("rock").track_indices, (std::vector<size_t>{1, 2}));
    EXPECT_EQ(s.searchByAlbum("blue").track_indices, (std::vector<size_t>{0}));
    EXPECT_EQ(s.searchByTitle("wild").track_indices, (std::vector<size_t>{1}));
    EXPECT_EQ(s.searchByYearRange(1970, 1989).track_indices, (std::vector<size_t>{1, 2}));
    EXPECT_EQ(s.searchByYearRange(1989, 1989).track_indices, (std::vector<size_t>{2}));
    EXPECT_TRUE(s.searchByYearRange(2000, 1990).track_indices.empty());
}

TEST(LibrarySearch, MaxResultsLimitsTheListButNotTheCount)
{
    LibrarySearch s(Lib());
    auto r = s.searchByArtist("lou", 1);
    EXPECT_EQ(r.track_indices, (std::vector<size_t>{1}));
    EXPECT_EQ(r.total_matches, 2u);
}

TEST(LibrarySearch, UniqueValuesSkipMissingTags)
{
    LibrarySearch s(Lib());
    auto artists = s.getUniqueArtists();
    EXPECT_EQ(artists.size(), 3u);
    EXPECT_NE(std::find(artists.begin(), artists.end(), "Lou Reed"), artists.end());
    EXPECT_EQ(s.getUniqueGenres().size(), 3u);
    EXPECT_EQ(s.getUniqueAlbums().size(), 4u);
}

TEST(LibrarySearch, CombiningResults)
{
    SearchResult a{{1, 2, 3}, 3};
    SearchResult b{{3, 4, 1}, 3};
    EXPECT_EQ(LibrarySearch::intersectResults(a, b).track_indices, (std::vector<size_t>{1, 3}));
    auto u = LibrarySearch::unionResults(a, b);
    EXPECT_EQ(u.track_indices, (std::vector<size_t>{1, 2, 3, 4}));
    EXPECT_EQ(u.total_matches, 4u);
}

TEST(LibrarySearch, EmptyLibrary)
{
    const std::vector<TrackMetadata> none;
    LibrarySearch s(none);
    EXPECT_EQ(s.size(), 0u);
    EXPECT_TRUE(s.searchByArtist("x").track_indices.empty());
    EXPECT_TRUE(s.getUniqueArtists().empty());
}
