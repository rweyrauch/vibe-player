/*
 * vibe-player
 * tests/unit/test_session.cpp
 *
 * Saving what was playing, and finding the place again.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "session.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

namespace
{
Playlist MakePlaylist(const std::vector<std::string> &paths)
{
    std::vector<TrackMetadata> tracks(paths.size());
    for (size_t i = 0; i < paths.size(); ++i)
        tracks[i].filepath = paths[i];
    return Playlist::fromTracks(tracks);
}

class SessionTest : public ::testing::Test
{
protected:
    TempDir home_;
    ScopedEnv env_{"HOME", home_.path().string()};
    // A name that isn't valid UTF-8 has to survive too
    Session session_{"/lists/trip.m3u", {"/m/a.mp3", "/m/b \xE9.mp3", "/m/c.mp3"}, 1, 83456, RepeatMode::One, {2, 1, 0}};
};
} // namespace

TEST_F(SessionTest, ReadsBackWhatWasSaved)
{
    EXPECT_FALSE(LoadSession());
    ASSERT_TRUE(SaveSession(session_));
    const std::optional<Session> loaded = LoadSession();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->source, session_.source);
    EXPECT_EQ(loaded->paths, session_.paths);
    EXPECT_EQ(loaded->index, 1U);
    EXPECT_EQ(loaded->position_ms, 83456);
    EXPECT_EQ(loaded->repeat, RepeatMode::One);
    EXPECT_EQ(loaded->order, session_.order);

    // Nothing else is left in the folder
    const auto folder = std::filesystem::path(SessionPath()).parent_path();
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(folder), {}), 1);

    ClearSession();
    EXPECT_FALSE(LoadSession());
}

TEST_F(SessionTest, IgnoresDamagedFiles)
{
    for (const std::string content : {"", "something else\n", "vibe-player session 1\nindex 0\n\n",
                                      "vibe-player session 1\nindex 5\n\n/m/a.mp3\n",
                                      "vibe-player session 1\nindex 0\nposition -4\n\n/m/a.mp3\n"})
    {
        WriteFile(SessionPath(), content);
        EXPECT_FALSE(LoadSession()) << content;
    }
}

TEST_F(SessionTest, DoesNotSaveWhatItCouldNotReadBack)
{
    session_.paths[0] = "/m/two\nlines.mp3";
    EXPECT_FALSE(SaveSession(session_));
    EXPECT_FALSE(LoadSession());
}

TEST_F(SessionTest, Description)
{
    EXPECT_EQ(session_.description(), "trip.m3u, track 2 of 3 at 1:23");
    session_.source.clear();
    session_.position_ms = 5000;
    EXPECT_EQ(session_.description(), "the playlist from standard input, track 2 of 3 at 0:05");
}

TEST_F(SessionTest, RestoresTheTrackAndPlayOrder)
{
    Playlist p = MakePlaylist(session_.paths);
    ASSERT_TRUE(MatchSession(session_, "", p)); // the same tracks, wherever they came from
    EXPECT_EQ(p.currentIndex(), 1U);
    EXPECT_EQ(p.nextIndex(), 0U);
    EXPECT_EQ(p.previousIndex(), 2U);
}

TEST_F(SessionTest, FindsTheTrackInAnEditedPlaylist)
{
    Playlist p = MakePlaylist({"/m/new.mp3", "/m/a.mp3", "/m/other.mp3", session_.paths[1]});
    ASSERT_TRUE(MatchSession(session_, session_.source, p));
    EXPECT_EQ(p.currentIndex(), 3U);
    EXPECT_FALSE(p.shuffled());

    Playlist without = MakePlaylist({"/m/new.mp3", "/m/a.mp3"});
    EXPECT_FALSE(MatchSession(session_, session_.source, without));
    EXPECT_EQ(without.currentIndex(), 0U);
}

TEST_F(SessionTest, OtherPlaylistsDoNotMatch)
{
    Playlist p = MakePlaylist({"/m/x.mp3", session_.paths[1]});
    EXPECT_FALSE(MatchSession(session_, "/lists/other.m3u", p));
    EXPECT_FALSE(MatchSession(session_, "", p));
    EXPECT_EQ(p.currentIndex(), 0U);
}

TEST_F(SessionTest, AnImpossiblePlayOrderIsIgnored)
{
    for (const std::vector<size_t> &order : {std::vector<size_t>{0, 1}, {0, 1, 1}, {0, 1, 3}, {0, 1, 2, 3}})
    {
        session_.order = order;
        Playlist p = MakePlaylist(session_.paths);
        ASSERT_TRUE(MatchSession(session_, "", p));
        EXPECT_FALSE(p.shuffled());
        EXPECT_EQ(p.currentIndex(), 1U);
    }
}
