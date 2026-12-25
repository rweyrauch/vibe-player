/*
 * vibe-player
 * tests/unit/test_volume_leveler.cpp
 *
 * Measuring loudness, and the gain that follows from it.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "loudness.h"
#include "make_test_media.h"
#include "playback.h"
#include "player.h"
#include "test_support.h"
#include "volume_leveler.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace
{
double Decibels(double factor)
{
    return 20.0 * std::log10(factor);
}

// A sine wave with a peak of so many dB, the same in every channel
std::vector<float> Tone(double frequency, double peak_db, double seconds, uint32_t rate, uint32_t channels)
{
    std::vector<float> samples;
    const double peak = std::pow(10.0, peak_db / 20.0);
    for (int i = 0; i < static_cast<int>(seconds * rate); ++i)
        samples.insert(samples.end(), channels,
                       static_cast<float>(peak * std::sin(2.0 * std::numbers::pi * frequency * i / rate)));
    return samples;
}

double MeasureTone(double frequency, double peak_db, uint32_t rate, uint32_t channels)
{
    LoudnessMeter meter(rate, channels);
    meter.add(Tone(frequency, peak_db, 5.0, rate, channels));
    const auto loudness = meter.result();
    return loudness ? loudness->lufs : 0.0;
}

// A mono WAV file of a tone at 16 kHz
void WriteTone(const std::string &path, double peak_db, double seconds = 1.0)
{
    const auto bytes = [](uint32_t value, int count)
    {
        std::string out;
        for (int i = 0; i < count; ++i)
            out += static_cast<char>((value >> (8 * i)) & 0xFF);
        return out;
    };
    std::string data;
    for (const float sample : Tone(1000.0, peak_db, seconds, 16000, 1))
        data += bytes(static_cast<uint32_t>(std::lround(sample * 32767.0F)), 2);
    const auto size = static_cast<uint32_t>(data.size());
    WriteFile(path, "RIFF" + bytes(36 + size, 4) + "WAVEfmt " + bytes(16, 4) + bytes(1, 2) + bytes(1, 2) +
                        bytes(16000, 4) + bytes(32000, 4) + bytes(2, 2) + bytes(16, 2) + "data" + bytes(size, 4) + data);
}

TrackMetadata Track(const std::string &path, const std::string &album = "", const std::string &artist = "")
{
    TrackMetadata track;
    track.filepath = path;
    track.duration_ms = 1000;
    if (!album.empty())
        track.album = album;
    if (!artist.empty())
        track.artist = artist;
    return track;
}

class VolumeLevelerTest : public ::testing::Test
{
protected:
    // The gain of a track in dB, once its loudness is known
    static double Gain(VolumeLeveler &leveler, const Playlist &playlist, size_t index)
    {
        leveler.prepare(playlist, index, std::nullopt);
        leveler.wait(std::chrono::seconds(20));
        return Decibels(leveler.gain(playlist, index));
    }

    TempDir dir_;
    std::string cache_ = dir_.file("cache/loudness");
};
} // namespace

TEST(LoudnessMeter, MeasuresTheTestSignalsOfTheStandard)
{
    // EBU Tech 3341: a 1 kHz tone in both channels is as loud as its peak level
    for (const uint32_t rate : {8000U, 22050U, 44100U, 48000U, 96000U})
    {
        EXPECT_NEAR(MeasureTone(1000.0, -23.0, rate, 2), -23.0, 0.1) << rate;
        EXPECT_NEAR(MeasureTone(1000.0, -33.0, rate, 2), -33.0, 0.1) << rate;
        // One channel is played by both speakers
        EXPECT_NEAR(MeasureTone(1000.0, -23.0, rate, 1), -23.0, 0.1) << rate;
    }
    EXPECT_LT(MeasureTone(30.0, -23.0, 48000, 2), -25.0); // Low notes sound less loud
}

TEST(LoudnessMeter, LeavesOutQuietPassages)
{
    // From the same document: only the middle part counts
    LoudnessMeter meter(48000, 2);
    meter.add(Tone(1000.0, -36.0, 10.0, 48000, 2));
    meter.add(Tone(1000.0, -23.0, 60.0, 48000, 2));
    meter.add(Tone(1000.0, -36.0, 10.0, 48000, 2));
    ASSERT_TRUE(meter.result());
    EXPECT_NEAR(meter.result()->lufs, -23.0, 0.1);
    EXPECT_NEAR(Decibels(meter.result()->peak), -23.0, 0.1);
}

TEST(LoudnessMeter, CopesWithOddInput)
{
    LoudnessMeter nothing(44100, 2);
    EXPECT_FALSE(nothing.result());
    nothing.add(std::vector<float>(88200, 0.0F));
    EXPECT_FALSE(nothing.result());

    LoudnessMeter brief(44100, 2);
    brief.add(Tone(1000.0, -20.0, 0.25, 44100, 2));
    ASSERT_TRUE(brief.result());
    EXPECT_NEAR(brief.result()->lufs, -20.0, 0.5);

    LoudnessMeter damaged(44100, 1);
    damaged.add(std::vector<float>{NAN, INFINITY, -INFINITY, 1e30F});
    damaged.add(Tone(1000.0, -20.0, 60.0, 44100, 1));
    ASSERT_TRUE(damaged.result());
    EXPECT_TRUE(std::isfinite(damaged.result()->lufs));
}

TEST(ReadLoudnessTags, ReadsReplayGain)
{
    const TempDir dir;
    const std::string path = dir.file("a.wav");
    ASSERT_TRUE(WriteTestWav(path, 100, {{"REPLAYGAIN_TRACK_GAIN", "-7.25 dB"}, {"REPLAYGAIN_TRACK_PEAK", "0.95"}}));
    auto loudness = ReadLoudnessTags(path);
    ASSERT_TRUE(loudness);
    EXPECT_NEAR(loudness->lufs, -10.75, 0.001);
    EXPECT_NEAR(loudness->peak, 0.95, 0.001);
    EXPECT_FALSE(loudness->album_lufs);

    ASSERT_TRUE(WriteTestWav(path, 100, {{"REPLAYGAIN_TRACK_GAIN", "+2 dB"}, {"REPLAYGAIN_ALBUM_GAIN", "-1.5 dB"}}));
    loudness = ReadLoudnessTags(path);
    ASSERT_TRUE(loudness);
    EXPECT_NEAR(loudness->lufs, -20.0, 0.001);
    EXPECT_NEAR(loudness->album_lufs.value_or(0.0), -16.5, 0.001);

    for (const char *bad : {"loud", "nan", "1e9 dB", ""})
    {
        ASSERT_TRUE(WriteTestWav(path, 100, {{"REPLAYGAIN_TRACK_GAIN", bad}, {"TITLE", "A"}}));
        EXPECT_FALSE(ReadLoudnessTags(path)) << bad;
    }
    EXPECT_FALSE(ReadLoudnessTags(dir.file("missing.mp3")));
}

TEST_F(VolumeLevelerTest, MakesTracksEquallyLoud)
{
    WriteTone(dir_.file("loud.wav"), -6.0);
    WriteTone(dir_.file("quiet.wav"), -22.0);
    WriteTone(dir_.file("faint.wav"), -50.0);
    WriteFile(dir_.file("bad.wav"), "not audio");
    const Playlist playlist = Playlist::fromTracks({Track(dir_.file("loud.wav")), Track(dir_.file("quiet.wav")),
                                                    Track(dir_.file("faint.wav")), Track(dir_.file("bad.wav"))});
    VolumeLeveler leveler(cache_);
    EXPECT_NEAR(Decibels(leveler.gain(playlist, 0)), -8.0, 0.1); // Not known yet
    EXPECT_NEAR(Gain(leveler, playlist, 0), -12.0, 0.2);
    EXPECT_NEAR(Gain(leveler, playlist, 1), 4.0, 0.2);
    EXPECT_NEAR(Gain(leveler, playlist, 2), 12.0, 0.1); // Not further
    EXPECT_NEAR(Gain(leveler, playlist, 3), -8.0, 0.1);
}

TEST_F(VolumeLevelerTest, DoesNotDistortWhatItTurnsUp)
{
    ASSERT_TRUE(WriteTestWav(dir_.file("a.wav"), 100,
                             {{"REPLAYGAIN_TRACK_GAIN", "9 dB"}, {"REPLAYGAIN_TRACK_PEAK", "0.5"}}));
    // Without a peak, the track might already use the full range
    ASSERT_TRUE(WriteTestWav(dir_.file("b.wav"), 100, {{"REPLAYGAIN_TRACK_GAIN", "9 dB"}}));
    const Playlist playlist = Playlist::fromTracks({Track(dir_.file("a.wav")), Track(dir_.file("b.wav"))});
    VolumeLeveler leveler(cache_);
    EXPECT_NEAR(Gain(leveler, playlist, 0), 6.02, 0.01);
    EXPECT_NEAR(Gain(leveler, playlist, 1), 0.0, 0.01);
}

TEST_F(VolumeLevelerTest, AClickDoesNotMakeATrackTooQuiet)
{
    ASSERT_TRUE(WriteTestWav(dir_.file("a.wav"), 100,
                             {{"REPLAYGAIN_TRACK_GAIN", "-3 dB"}, {"REPLAYGAIN_TRACK_PEAK", "50"}}));
    ASSERT_TRUE(WriteTestWav(dir_.file("b.wav"), 100,
                             {{"REPLAYGAIN_TRACK_GAIN", "3 dB"}, {"REPLAYGAIN_TRACK_PEAK", "50"}}));
    const Playlist playlist = Playlist::fromTracks({Track(dir_.file("a.wav")), Track(dir_.file("b.wav"))});
    VolumeLeveler leveler(cache_);
    EXPECT_NEAR(Gain(leveler, playlist, 0), -3.0, 0.01);
    EXPECT_NEAR(Gain(leveler, playlist, 1), 0.0, 0.01);
}

TEST_F(VolumeLevelerTest, MeasuresAgainWhenTheSavedLoudnessIsImpossible)
{
    const std::string path = dir_.file("a.wav");
    WriteTone(path, -10.0);
    const Playlist playlist = Playlist::fromTracks({Track(path)});
    const std::string mtime = std::to_string(MetadataExtractor::getFileModificationTime(path));
    for (const char *damaged : {" 111.38 0.5 ", " -999 0.5 ", " -11.38 -1 "})
    {
        std::string line = mtime;
        line.append(damaged).append(path).append("\n");
        WriteFile(cache_, line);
        VolumeLeveler leveler(cache_);
        EXPECT_NEAR(Gain(leveler, playlist, 0), -8.0, 0.2) << damaged;
    }
}

TEST_F(VolumeLevelerTest, KeepsTheDifferencesWithinAnAlbum)
{
    const std::string loud = dir_.file("loud.wav");
    const std::string quiet = dir_.file("quiet.wav");
    WriteTone(loud, -10.0);
    WriteTone(quiet, -30.0);
    VolumeLeveler leveler(cache_);

    const Playlist album = Playlist::fromTracks({Track(loud, "Album"), Track(quiet, "Album")});
    const double gain = Gain(leveler, album, 0);
    EXPECT_NEAR(gain, -5.0, 0.2); // Half the time at -10 is -13 on average
    EXPECT_DOUBLE_EQ(Gain(leveler, album, 1), gain);

    // Not next to each other, not the same album, or no album at all
    for (const Playlist &mixed :
         {Playlist::fromTracks({Track(loud, "Album"), Track(quiet, "Other"), Track(quiet, "Album")}),
          Playlist::fromTracks({Track(loud, "Unknown Album"), Track(quiet, "Unknown Album")}),
          Playlist::fromTracks({Track(loud, "Hits", "One"), Track(dir_.file("x/quiet.wav"), "Hits", "Two")}),
          Playlist::fromTracks({Track(loud), Track(quiet)})})
        EXPECT_NEAR(Gain(leveler, mixed, 0), -8.0, 0.2);

    // What counts is the order they are played in
    Playlist shuffled = Playlist::fromTracks({Track(loud, "Album"), Track(quiet, "Other"), Track(quiet, "Album")});
    shuffled.setPlayOrder({1, 2, 0});
    EXPECT_NEAR(Gain(leveler, shuffled, 0), -5.0, 0.2);
}

TEST_F(VolumeLevelerTest, RemembersWhatItMeasured)
{
    const std::string path = dir_.file("a song.wav");
    WriteTone(path, -6.0);
    const Playlist playlist = Playlist::fromTracks({Track(path)});
    double gain = 0.0;
    {
        VolumeLeveler leveler(cache_);
        gain = Gain(leveler, playlist, 0);
    }
    const std::string saved = ReadFile(cache_);
    EXPECT_TRUE(saved.ends_with(" " + path + "\n")) << saved;

    // Other content with the same time: it is not read again
    const auto time = std::filesystem::last_write_time(path);
    WriteTone(path, -20.0);
    std::filesystem::last_write_time(path, time);
    WriteFile(cache_, "nonsense\n1 2\n" + saved + "5 -1");
    {
        VolumeLeveler leveler(cache_);
        EXPECT_NEAR(Gain(leveler, playlist, 0), gain, 0.01);
    }
    // Changed since
    std::filesystem::last_write_time(path, time + std::chrono::seconds(5));
    VolumeLeveler leveler(cache_);
    EXPECT_NEAR(Gain(leveler, playlist, 0), 2.0, 0.2);
}

TEST_F(VolumeLevelerTest, StopsMeasuringWhenAskedForSomethingElse)
{
    const std::string path = dir_.file("long.wav");
    WriteTone(path, -10.0, 600.0);
    WriteTone(dir_.file("short.wav"), -10.0);
    const Playlist playlist = Playlist::fromTracks({Track(path), Track(dir_.file("short.wav"))});
    VolumeLeveler leveler(cache_);
    leveler.prepare(playlist, 0, std::nullopt);
    leveler.wait(std::chrono::milliseconds(1));
    EXPECT_NEAR(Gain(leveler, playlist, 1), -8.0, 0.2);
    leveler.prepare(playlist, 0, std::nullopt); // Ends while measuring
}

TEST_F(VolumeLevelerTest, TheTracksArePlayedEquallyLoud)
{
    WriteTone(dir_.file("a.wav"), -6.0, 1.5);
    WriteTone(dir_.file("b.wav"), -22.0, 1.5);
    Playlist playlist = Playlist::fromTracks({Track(dir_.file("a.wav")), Track(dir_.file("b.wav"))});
    VolumeLeveler leveler(cache_);
    Gain(leveler, playlist, 0);
    Gain(leveler, playlist, 1);

    AudioPlayer player;
    player.setVolume(0.0F); // Doesn't change what latestSamples() returns
    player.setLeveler(&leveler);
    if (!LoadFirstPlayable(player, playlist, false))
        GTEST_SKIP() << "no audio device available";
    player.play();
    std::vector<double> peaks(2);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!AdvanceIfFinished(player, playlist, RepeatMode::Off) && std::chrono::steady_clock::now() < deadline)
    {
        std::vector<float> samples(256);
        player.latestSamples(samples);
        double &peak = peaks[playlist.currentIndex()];
        // Not right after the change, when the samples may be of the track before
        if (player.getPosition() > 500)
            peak = std::max<double>(peak, *std::ranges::max_element(samples));
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    EXPECT_NEAR(Decibels(peaks[0]), -18.0, 0.3);
    EXPECT_NEAR(Decibels(peaks[1]), -18.0, 0.3);
}
