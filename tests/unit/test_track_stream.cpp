/*
 * vibe-player
 * tests/unit/test_track_stream.cpp
 *
 * Tracks that follow each other without a gap. These read the audio directly,
 * so they need no audio device.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "test_support.h"
#include "track_stream.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace
{
std::string LittleEndian(uint32_t value, int bytes)
{
    std::string out;
    for (int i = 0; i < bytes; ++i)
        out += static_cast<char>((value >> (8 * i)) & 0xFF);
    return out;
}

// A mono WAV file whose samples count up from first, so any gap or repeat shows
void WriteCountingWav(const std::string &path, int first, int count, uint32_t rate = 8000)
{
    std::string data;
    for (int i = 0; i < count; ++i)
        data += LittleEndian(static_cast<uint32_t>(first + i), 2);
    const auto size = static_cast<uint32_t>(data.size());
    WriteFile(path, "RIFF" + LittleEndian(36 + size, 4) + "WAVEfmt " + LittleEndian(16, 4) + LittleEndian(1, 2) +
                        LittleEndian(1, 2) + LittleEndian(rate, 4) + LittleEndian(rate * 2, 4) + LittleEndian(2, 2) +
                        LittleEndian(16, 2) + "data" + LittleEndian(size, 4) + data);
}

// Reads chunk frames at a time until nothing more comes
std::vector<float> ReadAll(TrackStream &stream, uint32_t chunk)
{
    std::vector<float> all;
    std::vector<float> buffer(static_cast<size_t>(chunk) * stream.channels());
    while (const uint32_t frames = stream.read(buffer.data(), chunk))
        all.insert(all.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(frames) * stream.channels());
    return all;
}

class TrackStreamTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        a_ = dir_.file("a.wav");
        b_ = dir_.file("b.wav");
        WriteCountingWav(a_, 1, 1000);
        WriteCountingWav(b_, 1001, 500);
    }

    TempDir dir_;
    std::string a_, b_;
    TrackStream stream_;
};
} // namespace

TEST_F(TrackStreamTest, TheGainChangesExactlyWithTheTrack)
{
    ASSERT_TRUE(stream_.open(a_));
    stream_.setGain(2.0F);
    ASSERT_TRUE(stream_.queueNext(b_, 7));
    stream_.setNextGain(4.0F);
    const std::vector<float> samples = ReadAll(stream_, 77);
    ASSERT_EQ(samples.size(), 1500U);
    for (size_t i = 0; i < samples.size(); ++i)
        ASSERT_EQ(std::lround(samples[i] * 32768.0F), (static_cast<long>(i) + 1) * (i < 1000 ? 2 : 4));
    // Meant for the track before, until takeAdvance() was called
    stream_.setGain(3.0F);
    ASSERT_TRUE(stream_.takeAdvance());
    ASSERT_TRUE(stream_.rewind());
    float sample = 0.0F;
    ASSERT_EQ(stream_.read(&sample, 1), 1U);
    EXPECT_EQ(std::lround(sample * 32768.0F), 4004);
    // The next file starts over
    ASSERT_TRUE(stream_.open(a_));
    ASSERT_EQ(stream_.read(&sample, 1), 1U);
    EXPECT_EQ(std::lround(sample * 32768.0F), 1);
}

TEST_F(TrackStreamTest, TheGainChangesGraduallyWithinATrack)
{
    const std::string path = dir_.file("long.wav");
    WriteCountingWav(path, 1000, 8000);
    ASSERT_TRUE(stream_.open(path));
    float sample = 0.0F;
    ASSERT_EQ(stream_.read(&sample, 1), 1U);
    stream_.setGain(0.75F);
    const std::vector<float> samples = ReadAll(stream_, 500);
    ASSERT_EQ(samples.size(), 7999U);
    float before = 1.0F;
    for (size_t i = 0; i < samples.size(); ++i)
    {
        const float gain = samples[i] * 32768.0F / static_cast<float>(1001 + i);
        ASSERT_NEAR(gain, before, 0.0002F) << i;
        before = gain;
    }
    EXPECT_NEAR(before, 0.75F, 0.0001F); // Half a second at this rate
}

TEST_F(TrackStreamTest, TheNextTrackFollowsOnTheVeryNextSample)
{
    for (const uint32_t chunk : {1U, 77U, 1000U, 4096U})
    {
        ASSERT_TRUE(stream_.open(a_));
        ASSERT_TRUE(stream_.queueNext(b_, 7));
        const std::vector<float> samples = ReadAll(stream_, chunk);
        ASSERT_EQ(samples.size(), 1500U) << chunk;
        for (size_t i = 0; i < samples.size(); ++i)
            ASSERT_EQ(std::lround(samples[i] * 32768.0F), static_cast<long>(i) + 1) << chunk;
        EXPECT_TRUE(stream_.finished());
        EXPECT_EQ(stream_.takeAdvance(), 7U);
        EXPECT_FALSE(stream_.takeAdvance()); // only once
    }
}

TEST_F(TrackStreamTest, PositionAndDurationAreTheNewTracks)
{
    ASSERT_TRUE(stream_.open(a_));
    ASSERT_TRUE(stream_.queueNext(b_, 7));
    EXPECT_EQ(stream_.duration(), 125);
    std::vector<float> buffer(1080);
    ASSERT_EQ(stream_.read(buffer.data(), 1080), 1080U);
    EXPECT_EQ(stream_.position(), 10);
    EXPECT_EQ(stream_.duration(), 63); // 62.5 ms
    EXPECT_FALSE(stream_.finished());

    // Seeking stays within the new track
    ASSERT_TRUE(stream_.seek(0));
    ASSERT_EQ(stream_.read(buffer.data(), 1), 1U);
    EXPECT_EQ(std::lround(buffer[0] * 32768.0F), 1001);
}

TEST_F(TrackStreamTest, AThirdTrackCanBeQueuedOnceTheSecondPlays)
{
    ASSERT_TRUE(stream_.open(a_));
    ASSERT_TRUE(stream_.queueNext(b_, 7));
    std::vector<float> buffer(1200);
    ASSERT_EQ(stream_.read(buffer.data(), 1200), 1200U);
    ASSERT_TRUE(stream_.takeAdvance());
    ASSERT_TRUE(stream_.queueNext(a_, 7));
    EXPECT_EQ(ReadAll(stream_, 64).size(), 1300U);
}

TEST_F(TrackStreamTest, SeekingBackKeepsTheQueuedTrack)
{
    ASSERT_TRUE(stream_.open(a_));
    ASSERT_TRUE(stream_.queueNext(b_, 7));
    std::vector<float> buffer(900);
    ASSERT_EQ(stream_.read(buffer.data(), 900), 900U);
    ASSERT_TRUE(stream_.rewind());
    EXPECT_EQ(ReadAll(stream_, 64).size(), 1500U);
}

TEST_F(TrackStreamTest, OtherFormatsAndUnreadableFilesAreNotQueued)
{
    const std::string other_rate = dir_.file("rate.wav");
    WriteCountingWav(other_rate, 1, 100, 16000);
    WriteFile(dir_.file("bad.mp3"), "not audio");
    for (const std::string &next : {other_rate, dir_.file("bad.mp3"), dir_.file("missing.wav")})
    {
        ASSERT_TRUE(stream_.open(a_));
        EXPECT_FALSE(stream_.queueNext(next, 7)) << next;
        EXPECT_EQ(ReadAll(stream_, 64).size(), 1000U);
        EXPECT_TRUE(stream_.finished());
        EXPECT_FALSE(stream_.takeAdvance());
    }
}

TEST_F(TrackStreamTest, TheQueuedTrackCanBeReplacedOrDropped)
{
    ASSERT_TRUE(stream_.open(a_));
    ASSERT_TRUE(stream_.queueNext(a_, 1));
    ASSERT_TRUE(stream_.queueNext(b_, 2));
    EXPECT_EQ(ReadAll(stream_, 64).size(), 1500U);
    EXPECT_EQ(stream_.takeAdvance(), 2U);

    ASSERT_TRUE(stream_.open(a_));
    ASSERT_TRUE(stream_.queueNext(b_, 2));
    stream_.clearNext();
    EXPECT_EQ(ReadAll(stream_, 64).size(), 1000U);
    EXPECT_FALSE(stream_.takeAdvance());
}

TEST_F(TrackStreamTest, ATrackThatHasTakenOverIsNotReplaced)
{
    ASSERT_TRUE(stream_.open(a_));
    ASSERT_TRUE(stream_.queueNext(b_, 2));
    std::vector<float> buffer(1200);
    ASSERT_EQ(stream_.read(buffer.data(), 1200), 1200U);
    EXPECT_FALSE(stream_.queueNext(a_, 1)); // too late: takeAdvance() comes first
    EXPECT_EQ(stream_.takeAdvance(), 2U);
    EXPECT_TRUE(stream_.queueNext(a_, 1));
    EXPECT_EQ(ReadAll(stream_, 64).size(), 1300U);
}

TEST_F(TrackStreamTest, NothingToReadWhenClosed)
{
    float sample = 0.0F;
    EXPECT_FALSE(stream_.isOpen());
    EXPECT_FALSE(stream_.queueNext(a_, 7));
    EXPECT_EQ(stream_.read(&sample, 1), 0U);
}

// tone1.mp3 and tone2.mp3 are one steady tone, cut after 75 CD sectors (one second),
// and don't say how much silence the encoder added. See make_tone_mp3s.sh.
TEST_F(TrackStreamTest, SilenceAddedByMp3EncodersIsLeftOut)
{
    const std::string media = TEST_MEDIA_DIR;
    ASSERT_TRUE(stream_.open(media + "/tone1.mp3"));
    EXPECT_EQ(stream_.duration(), 1000);
    ASSERT_TRUE(stream_.queueNext(media + "/tone2.mp3", 7));
    const std::vector<float> samples = ReadAll(stream_, 512);
    ASSERT_EQ(samples.size(), 2U * 44100U);

    const auto level = [&](size_t begin)
    {
        double sum = 0.0;
        for (size_t i = begin; i < begin + 100; ++i)
            sum += static_cast<double>(samples[i]) * samples[i];
        return std::sqrt(sum / 100.0);
    };
    const double usual = level(20000);
    for (size_t begin = 43000; begin < 45200; begin += 50)
        EXPECT_NEAR(level(begin), usual, usual * 0.3) << "at " << begin;
}
