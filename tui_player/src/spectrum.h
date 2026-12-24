/*
 * vibe-player
 * tui_player/src/spectrum.h
 *
 * Turns the audio that is playing into the bars of tui-player's spectrum.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef SPECTRUM_H
#define SPECTRUM_H

#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Spectrum
{
public:
    // The number of samples to look at: about a tenth of a second
    static constexpr size_t kWindow = 4096;

    Spectrum();

    // Moves the bars on by some seconds to show these kWindow samples. Bars rise at
    // once and fall slowly. With no samples, they only fall. The bars go from low to
    // high frequencies, each from 0 to 1.
    const std::vector<float> &update(std::span<const float> samples, uint32_t sample_rate, size_t bar_count,
                                     double seconds);

    // Whether all bars are down
    bool isFlat() const;

private:
    std::vector<float> window_;
    std::vector<std::complex<float>> bins_;
    std::vector<float> bars_;
};

// The character for one cell of a bar: row 0 is the lowest of rows. A bar has
// eight steps in each cell.
const char *BarCell(float level, int row, int rows);

// The height of the spectrum on a terminal with this many rows; 0 if there is
// no room for one
int SpectrumRows(int terminal_rows);

#endif // SPECTRUM_H
