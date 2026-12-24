/*
 * vibe-player
 * tui_player/src/spectrum.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "spectrum.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>

namespace
{
constexpr double kLowest = 40.0;     // Hz
constexpr double kHighest = 16000.0; // Hz
// What the height of the bars covers: from this loudness to the loudest possible
constexpr double kFloorDb = -60.0;
// Music gets quieter towards high frequencies. This evens that out, around 1 kHz.
constexpr double kTiltDbPerOctave = 3.0;
constexpr double kFallPerSecond = 1.8; // of the full height

// The fast Fourier transform, in place. The size must be a power of 2.
void Transform(std::vector<std::complex<float>> &values)
{
    const size_t size = values.size();
    const int bits = std::countr_zero(size);
    for (size_t i = 0; i < size; ++i)
    {
        size_t reversed = 0;
        for (int bit = 0; bit < bits; ++bit)
        {
            reversed |= ((i >> bit) & 1) << (bits - 1 - bit);
        }
        if (i < reversed)
        {
            std::swap(values[i], values[reversed]);
        }
    }
    for (size_t half = 1; half < size; half *= 2)
    {
        const std::complex<double> step = std::polar(1.0, -std::numbers::pi / static_cast<double>(half));
        std::complex<double> turn = 1.0;
        for (size_t i = 0; i < half; ++i, turn *= step)
        {
            const std::complex<float> factor(turn);
            for (size_t j = i; j < size; j += 2 * half)
            {
                const std::complex<float> odd = values[j + half] * factor;
                values[j + half] = values[j] - odd;
                values[j] += odd;
            }
        }
    }
}
} // namespace

Spectrum::Spectrum() : window_(kWindow), bins_(kWindow)
{
    // Fading in and out (a Hann window) keeps a pure tone from showing up everywhere
    for (size_t i = 0; i < kWindow; ++i)
    {
        window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / kWindow));
    }
}

const std::vector<float> &Spectrum::update(std::span<const float> samples, uint32_t sample_rate, size_t bar_count,
                                           double seconds)
{
    bars_.resize(bar_count);
    const auto fall = static_cast<float>(kFallPerSecond * std::max(0.0, seconds));
    for (float &bar : bars_)
    {
        bar = std::max(0.0f, bar - fall);
    }
    if (samples.size() != kWindow || sample_rate == 0 || bar_count == 0)
    {
        return bars_;
    }

    for (size_t i = 0; i < kWindow; ++i)
    {
        bins_[i] = samples[i] * window_[i];
    }
    Transform(bins_);

    // The strength at a place between two bins, where a full-scale tone has 1
    constexpr size_t kLastBin = kWindow / 2;
    const auto strength = [this](size_t bin) { return std::abs(bins_[bin]) * 4.0 / kWindow; };
    const auto strength_between = [&](double place)
    {
        const size_t bin = std::min(static_cast<size_t>(place), kLastBin - 1);
        return std::lerp(strength(bin), strength(bin + 1), std::clamp(place - static_cast<double>(bin), 0.0, 1.0));
    };

    // Each bar covers the same part of an octave. At the low end, that is less
    // than one bin.
    const double bins_per_hz = static_cast<double>(kWindow) / sample_rate;
    const double highest = std::min(kHighest, sample_rate / 2.0);
    const auto frequency = [&](size_t bar)
    { return kLowest * std::pow(highest / kLowest, static_cast<double>(bar) / static_cast<double>(bar_count)); };
    for (size_t bar = 0; bar < bar_count; ++bar)
    {
        const double from = frequency(bar), to = frequency(bar + 1);
        double loudest = std::max(strength_between(from * bins_per_hz), strength_between(to * bins_per_hz));
        for (auto bin = static_cast<size_t>(std::ceil(from * bins_per_hz));
             bin <= std::min(static_cast<size_t>(to * bins_per_hz), kLastBin); ++bin)
        {
            loudest = std::max(loudest, strength(bin));
        }
        const double tilt = kTiltDbPerOctave * std::log2(std::sqrt(from * to) / 1000.0);
        const double db = 20.0 * std::log10(std::max(loudest, 1e-9)) + tilt;
        const auto level = static_cast<float>(std::clamp(1.0 - db / kFloorDb, 0.0, 1.0));
        bars_[bar] = std::max(bars_[bar], level);
    }
    return bars_;
}

bool Spectrum::isFlat() const
{
    return std::ranges::all_of(bars_, [](float bar) { return bar <= 0.0f; });
}

const char *BarCell(float level, int row, int rows)
{
    static constexpr std::array<const char *, 9> kCells = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    const int steps = static_cast<int>(std::lround(std::clamp(level, 0.0f, 1.0f) * static_cast<float>(rows * 8)));
    return kCells[static_cast<size_t>(std::clamp(steps - row * 8, 0, 8))];
}

int SpectrumRows(int terminal_rows)
{
    // The album art needs 5 rows, and everything else 12
    constexpr int kFewest = 3, kMost = 8;
    const int room = terminal_rows - 12;
    return room - 5 < kFewest ? 0 : std::clamp(room / 4, kFewest, kMost);
}
