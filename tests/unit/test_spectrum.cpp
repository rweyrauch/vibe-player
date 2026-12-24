/*
 * vibe-player
 * tests/unit/test_spectrum.cpp
 *
 * Handing over samples from the audio thread, and making bars of them.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "sample_tap.h"
#include "spectrum.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>
#include <thread>
#include <vector>

namespace
{
constexpr uint32_t kRate = 44100;
constexpr size_t kBars = 27;

std::vector<float> Tone(double frequency, double loudness)
{
    std::vector<float> samples(Spectrum::kWindow);
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i] = static_cast<float>(loudness * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) / kRate));
    return samples;
}

size_t HighestBar(const std::vector<float> &bars)
{
    return static_cast<size_t>(std::ranges::max_element(bars) - bars.begin());
}

// The bar that covers a frequency
size_t BarOf(double frequency)
{
    return static_cast<size_t>(kBars * std::log(frequency / 40.0) / std::log(16000.0 / 40.0));
}
} // namespace

TEST(SampleTap, MixesChannelsAndKeepsTheLatest)
{
    SampleTap tap;
    std::vector<float> latest(4, 9.0f);
    tap.latest(latest);
    EXPECT_EQ(latest, std::vector<float>(4, 0.0f));

    const std::vector<float> stereo = {1.0f, 0.0f, 0.5f, 0.5f, -1.0f, 1.0f};
    tap.write(stereo.data(), 3, 2);
    tap.latest(latest);
    EXPECT_EQ(latest, std::vector<float>({0.0f, 0.5f, 0.5f, 0.0f}));

    // Around the end of the buffer
    std::vector<float> many(SampleTap::kCapacity + 10);
    for (size_t i = 0; i < many.size(); ++i)
        many[i] = static_cast<float>(i);
    tap.write(many.data(), many.size(), 1);
    tap.latest(latest);
    const auto last = static_cast<float>(many.size() - 1);
    EXPECT_EQ(latest, std::vector<float>({last - 3, last - 2, last - 1, last}));
}

TEST(SampleTap, CanBeReadWhileWriting)
{
    SampleTap tap;
    // The reader could be held up for any time, so the writer never gets so far
    // ahead that it writes over what is being read
    constexpr size_t kBlock = 480, kBlocks = 2000, kAhead = 16;
    static_assert(kBlock * kAhead < SampleTap::kCapacity / 2);
    std::atomic<size_t> written{0}, seen{0};
    std::thread audio([&]
                      {
        std::vector<float> block(kBlock);
        float next = 0.0f;
        for (size_t i = 0; i < kBlocks; ++i)
        {
            while (i >= seen + kAhead)
                std::this_thread::yield();
            for (float &sample : block)
                sample = next++;
            tap.write(block.data(), block.size(), 1);
            ++written;
        } });
    std::vector<float> latest(256);
    bool in_order = true;
    while (seen < kBlocks)
    {
        seen = written.load();
        tap.latest(latest);
        for (size_t i = 1; i < latest.size(); ++i)
            in_order = in_order && (latest[i] == latest[i - 1] + 1 || latest[i - 1] == 0.0f);
    }
    audio.join();
    EXPECT_TRUE(in_order);
}

TEST(Spectrum, ShowsAToneInItsBar)
{
    for (const double frequency : {60.0, 220.0, 1000.0, 5000.0, 12000.0})
    {
        SCOPED_TRACE(frequency);
        Spectrum spectrum;
        const auto &bars = spectrum.update(Tone(frequency, 0.5), kRate, kBars, 0.03);
        ASSERT_EQ(bars.size(), kBars);
        const size_t highest = HighestBar(bars), expected = BarOf(frequency);
        // Low tones are about as wide as a bar
        EXPECT_LE(highest > expected ? highest - expected : expected - highest, 1u);
        EXPECT_GT(bars[highest], 0.6f);
        // Far away from it, there is nothing
        EXPECT_LT(bars[(expected + kBars / 2) % kBars], 0.1f);
    }
}

TEST(Spectrum, LouderIsHigher)
{
    Spectrum quiet, loud;
    const float low = quiet.update(Tone(1000, 0.01), kRate, kBars, 0.03)[BarOf(1000)];
    const float high = loud.update(Tone(1000, 0.1), kRate, kBars, 0.03)[BarOf(1000)];
    EXPECT_NEAR(high - low, 20.0f / 60.0f, 0.02f); // 20 dB of the 60 shown
}

TEST(Spectrum, FallsSlowlyAndEndsFlat)
{
    Spectrum spectrum;
    EXPECT_TRUE(spectrum.isFlat());
    const float top = spectrum.update(Tone(1000, 0.5), kRate, kBars, 0.03)[BarOf(1000)];
    const float later = spectrum.update({}, kRate, kBars, 0.1)[BarOf(1000)];
    EXPECT_LT(later, top);
    EXPECT_GT(later, 0.0f);
    EXPECT_FALSE(spectrum.isFlat());
    spectrum.update(std::vector<float>(Spectrum::kWindow), kRate, kBars, 2.0); // silence
    EXPECT_TRUE(spectrum.isFlat());
}

TEST(Spectrum, CopesWithOddInput)
{
    Spectrum spectrum;
    EXPECT_TRUE(spectrum.update(Tone(1000, 1), kRate, 0, 0.03).empty());
    EXPECT_EQ(spectrum.update(Tone(1000, 1), 8000, 5, 0.03).size(), 5u); // 16 kHz isn't in the file
    EXPECT_EQ(spectrum.update(Tone(1000, 1), 0, 7, -1.0).size(), 7u);
}

TEST(Spectrum, DrawsBarsInEighths)
{
    EXPECT_STREQ(BarCell(0.0f, 0, 4), " ");
    EXPECT_STREQ(BarCell(1.0f, 3, 4), "█");
    EXPECT_STREQ(BarCell(0.5f, 1, 4), "█");
    EXPECT_STREQ(BarCell(0.5f, 2, 4), " ");
    EXPECT_STREQ(BarCell(0.125f, 0, 4), "▄");
    EXPECT_STREQ(BarCell(7.0f, 0, 4), "█");
}

TEST(Spectrum, LeavesRoomForTheAlbumArt)
{
    EXPECT_EQ(SpectrumRows(15), 0);
    EXPECT_EQ(SpectrumRows(19), 0);
    EXPECT_EQ(SpectrumRows(20), 3);
    EXPECT_EQ(SpectrumRows(24), 3);
    EXPECT_EQ(SpectrumRows(40), 7);
    EXPECT_EQ(SpectrumRows(200), 8);
}
