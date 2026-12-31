/*
 * vibe-player
 * tests/unit/test_playback.cpp
 *
 * AudioPlayer and the track-change helpers shared by both players. These play
 * short silent WAV files, through the default audio device or, without one,
 * miniaudio's null device.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "make_test_media.h"
#include "playback.h"
#include "player.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

namespace
{
// Waits up to timeout for the player to reach the end of its track
bool WaitForEnd(const AudioPlayer &player, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (player.hasFinished())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

class PlaybackTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        good_a_ = dir_.file("a.wav");
        good_b_ = dir_.file("b.wav");
        bad_ = dir_.file("bad.mp3");
        missing_ = dir_.file("missing.wav");
        ASSERT_TRUE(WriteTestWav(good_a_, 300));
        ASSERT_TRUE(WriteTestWav(good_b_, 300));
        WriteFile(bad_, "not audio");
        AudioPlayer probe;
        if (!probe.loadFile(good_a_))
            GTEST_SKIP() << "no audio device available";
    }

    // A playlist of the given paths, read the way the players read them
    Playlist Make(const std::vector<std::string> &paths)
    {
        std::string text;
        for (const auto &p : paths)
            text += p + "\n";
        auto p = Playlist::fromText(text, "", "test");
        EXPECT_TRUE(p);
        p->extractAllMetadata();
        return *p;
    }

    TempDir dir_;
    std::string good_a_, good_b_, bad_, missing_;
};
} // namespace

TEST_F(PlaybackTest, LoadsAndReportsTheDuration)
{
    AudioPlayer player;
    ASSERT_TRUE(player.loadFile(good_a_));
    EXPECT_NEAR(static_cast<double>(player.getDuration()), 300.0, 20.0);
    EXPECT_EQ(player.getPosition(), 0);
    EXPECT_FALSE(player.isPlaying());
    EXPECT_FALSE(player.hasFinished());
    EXPECT_FALSE(player.loadFile(bad_));
    EXPECT_FALSE(player.loadFile(missing_));
}

TEST_F(PlaybackTest, PlaysToTheEnd)
{
    AudioPlayer player;
    ASSERT_TRUE(player.loadFile(good_a_));
    player.play();
    EXPECT_TRUE(player.isPlaying());
    EXPECT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
}

TEST_F(PlaybackTest, PauseStopSeekAndVolume)
{
    AudioPlayer player;
    ASSERT_TRUE(player.loadFile(good_a_));
    player.play();
    player.pause();
    EXPECT_TRUE(player.isPaused());
    player.seek(150);
    EXPECT_NEAR(static_cast<double>(player.getPosition()), 150.0, 5.0);
    player.seek(-50);
    EXPECT_EQ(player.getPosition(), 0);
    player.stop();
    EXPECT_FALSE(player.isPlaying());

    player.setVolume(0.5f);
    EXPECT_FLOAT_EQ(player.getVolume(), 0.5f);
    player.setVolume(7.0f);
    EXPECT_FLOAT_EQ(player.getVolume(), 1.0f);
    player.setVolume(-1.0f);
    EXPECT_FLOAT_EQ(player.getVolume(), 0.0f);
}

TEST_F(PlaybackTest, SeekPastTheEndFinishesTheTrack)
{
    AudioPlayer player;
    ASSERT_TRUE(player.loadFile(good_a_));
    player.play();
    player.seek(10'000'000);
    EXPECT_TRUE(WaitForEnd(player, std::chrono::seconds(2)));
}

TEST_F(PlaybackTest, LoadFirstPlayableSkipsUnreadableTracks)
{
    AudioPlayer player;
    Playlist p = Make({missing_, bad_, good_b_});
    size_t skipped = 0;
    ASSERT_TRUE(LoadFirstPlayable(player, p, false, &skipped));
    EXPECT_EQ(p.currentIndex(), 2u);
    EXPECT_EQ(skipped, 2u);
}

TEST_F(PlaybackTest, LoadFirstPlayableWrapsOnlyWhenAsked)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, bad_});
    p.setIndex(1);
    EXPECT_FALSE(LoadFirstPlayable(player, p, /*wrap=*/false));
    p.setIndex(1);
    ASSERT_TRUE(LoadFirstPlayable(player, p, /*wrap=*/true));
    EXPECT_EQ(p.currentIndex(), 0u);
}

TEST_F(PlaybackTest, LoadFirstPlayableFailsWhenNothingLoads)
{
    AudioPlayer player;
    Playlist p = Make({bad_, missing_});
    size_t skipped = 0;
    EXPECT_FALSE(LoadFirstPlayable(player, p, true, &skipped));
    EXPECT_EQ(skipped, 2u);
}

TEST_F(PlaybackTest, JumpToTrackSkipsInTheDirectionOfTravel)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, bad_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));

    EXPECT_TRUE(JumpToTrack(player, p, 1, +1)); // next: skips the bad track
    EXPECT_EQ(p.currentIndex(), 2u);
    EXPECT_TRUE(player.isPlaying());

    EXPECT_TRUE(JumpToTrack(player, p, 1, -1)); // previous: skips it the other way
    EXPECT_EQ(p.currentIndex(), 0u);

    EXPECT_FALSE(JumpToTrack(player, p, 9, +1)); // out of range
    EXPECT_EQ(p.currentIndex(), 0u);
}

TEST_F(PlaybackTest, JumpToTrackStaysPutWhenNothingLoads)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, bad_, missing_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play();
    player.seek(100);
    size_t skipped = 0;
    EXPECT_FALSE(JumpToTrack(player, p, 1, +1, &skipped));
    EXPECT_EQ(skipped, 2u);
    EXPECT_EQ(p.currentIndex(), 0u);
    EXPECT_TRUE(player.isPlaying());
    EXPECT_GE(player.getPosition(), 90);
}

TEST_F(PlaybackTest, AdvanceIfFinishedMovesOnAndStopsAtTheEnd)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play(); // not polled until the end, so nothing is queued
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::Off));
    EXPECT_EQ(p.currentIndex(), 1u);
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
    EXPECT_TRUE(AdvanceIfFinished(player, p, RepeatMode::Off)); // end of the playlist
}

TEST_F(PlaybackTest, AdvanceIfFinishedRepeats)
{
    AudioPlayer player;
    Playlist p = Make({good_a_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, true));
    player.play();
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::All));
    EXPECT_EQ(p.currentIndex(), 0u);
    EXPECT_TRUE(player.isPlaying());
}

// Polls the way the players do until the playlist gets to index
static bool PollUntilIndex(AudioPlayer &player, Playlist &p, size_t index, RepeatMode repeat, bool *finished)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline)
    {
        *finished = *finished || player.hasFinished();
        if (AdvanceIfFinished(player, p, repeat))
            return false;
        if (p.currentIndex() == index)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

TEST_F(PlaybackTest, TracksFollowWithoutStopping)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play();
    bool finished = false;
    EXPECT_TRUE(PollUntilIndex(player, p, 1, RepeatMode::All, &finished));
    EXPECT_TRUE(player.isPlaying());
    EXPECT_TRUE(PollUntilIndex(player, p, 0, RepeatMode::All, &finished)); // and around again
    EXPECT_TRUE(player.isPlaying());
    EXPECT_FALSE(finished); // it never stopped in between
}

TEST_F(PlaybackTest, AQueuedTrackMayAlsoHaveEnded)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::Off)); // queues the second track
    EXPECT_EQ(p.currentIndex(), 0u);
    player.play();
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3))); // of both
    EXPECT_TRUE(AdvanceIfFinished(player, p, RepeatMode::Off));
    EXPECT_EQ(p.currentIndex(), 1u);
}

TEST_F(PlaybackTest, AnUnreadableTrackIsStillSkipped)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, bad_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play();
    bool finished = false;
    EXPECT_TRUE(PollUntilIndex(player, p, 2, RepeatMode::Off, &finished));
    EXPECT_TRUE(player.isPlaying());
}

TEST_F(PlaybackTest, JumpingDropsTheQueuedTrack)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, good_b_, good_a_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play();
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::Off)); // queues the second track
    ASSERT_TRUE(JumpToTrack(player, p, 2, +1));
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
    EXPECT_TRUE(AdvanceIfFinished(player, p, RepeatMode::Off));
    EXPECT_EQ(p.currentIndex(), 2u);
}

TEST_F(PlaybackTest, RepeatOnePlaysTheSameTrackAgain)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play();
    // Three times its length, with and without polling in time to queue it
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(900);
    while (std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_FALSE(AdvanceIfFinished(player, p, RepeatMode::One));
        ASSERT_EQ(p.currentIndex(), 0u);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_TRUE(player.isPlaying());
    player.clearNext();
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::One));
    EXPECT_EQ(p.currentIndex(), 0u);
    EXPECT_TRUE(player.isPlaying());
}

TEST_F(PlaybackTest, TurningRepeatOffDropsTheQueuedTrack)
{
    AudioPlayer player;
    Playlist p = Make({good_a_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::One)); // queues it again
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::Off));
    player.play();
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
    EXPECT_TRUE(AdvanceIfFinished(player, p, RepeatMode::Off));
}

TEST_F(PlaybackTest, ShufflingAfterTheChangeOfTrackKeepsTheRightTrack)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, good_b_, good_a_, good_b_, good_a_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::Off)); // queues the second track
    player.play();
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3))); // of both
    // The player is on the second track, but the playlist doesn't know yet
    p.setShuffle(true);
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::Off));
    EXPECT_EQ(p.previousIndex(), 1u);
    size_t left = 0;
    while (p.advance())
        ++left;
    EXPECT_EQ(left, 3u); // of six: two played and one playing
}

TEST_F(PlaybackTest, AnotherPlaylistTakesOverWithoutStopping)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, bad_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play();
    player.pause();
    player.seek(100);
    bool extra_first = true;
    ASSERT_TRUE(ReplacePlaylist(player, p, Make({good_b_, good_a_, bad_}), false, extra_first));
    EXPECT_FALSE(extra_first);
    EXPECT_EQ(p.size(), 3u);
    EXPECT_EQ(p.currentIndex(), 1u);
    EXPECT_TRUE(player.isPaused());
    EXPECT_GE(player.getPosition(), 95);

    // Without the current track, that one comes first until it has ended
    p.setShuffle(true);
    ASSERT_TRUE(ReplacePlaylist(player, p, Make({good_b_, good_b_}), false, extra_first));
    EXPECT_TRUE(extra_first);
    EXPECT_TRUE(p.shuffled());
    EXPECT_EQ(p.size(), 3u);
    EXPECT_EQ(p.current().filepath, good_a_);
    EXPECT_GE(player.getPosition(), 95);
    RemoveTrack(player, p, 0); // Not while it is the current one
    EXPECT_EQ(p.size(), 3u);
    player.play();
    ASSERT_TRUE(WaitForEnd(player, std::chrono::seconds(3)));
    EXPECT_FALSE(AdvanceIfFinished(player, p, RepeatMode::Off));
    RemoveTrack(player, p, 0);
    EXPECT_EQ(p.size(), 2u);
    EXPECT_EQ(p.current().filepath, good_b_);
}

TEST_F(PlaybackTest, AnotherPlaylistStartsWhenNothingPlays)
{
    AudioPlayer player;
    Playlist p = Make({good_a_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    bool extra_first = false;
    EXPECT_FALSE(ReplacePlaylist(player, p, Make({bad_, missing_}), false, extra_first));
    EXPECT_EQ(p.current().filepath, good_a_);
    ASSERT_TRUE(ReplacePlaylist(player, p, Make({bad_, good_b_}), false, extra_first));
    EXPECT_EQ(p.currentIndex(), 1u);
    EXPECT_FALSE(player.isPlaying());
    ASSERT_TRUE(ReplacePlaylist(player, p, Make({good_a_, good_b_}), true, extra_first));
    EXPECT_EQ(p.currentIndex(), 0u);
    EXPECT_FALSE(extra_first);
    EXPECT_TRUE(player.isPlaying());
}

TEST_F(PlaybackTest, AQueuedTrackIsNotTakenForOneOfTheNewPlaylist)
{
    AudioPlayer player;
    Playlist p = Make({good_a_, good_b_});
    ASSERT_TRUE(LoadFirstPlayable(player, p, false));
    player.play();
    AdvanceIfFinished(player, p, RepeatMode::Off); // Queues b
    player.seek(290);
    std::this_thread::sleep_for(std::chrono::milliseconds(150)); // Goes on to b
    bool extra_first = false;
    ASSERT_TRUE(ReplacePlaylist(player, p, Make({good_b_, good_a_, good_a_}), false, extra_first));
    EXPECT_EQ(p.current().filepath, good_b_);
    EXPECT_EQ(p.currentIndex(), 0u);
    EXPECT_FALSE(player.takeAdvance());
}
