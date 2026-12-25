/*
 * vibe-player
 * common/include/loudness.h
 *
 * How loud a track sounds, from its ReplayGain tags or by measuring it.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef LOUDNESS_H
#define LOUDNESS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

struct Loudness
{
    double lufs = 0.0; // the usual unit: 0 is the loudest possible, music is around -8 to -20
    double peak = 1.0; // the highest sample, 1.0 being full scale
    // Of the whole album, if the tags say
    std::optional<double> album_lufs;
    std::optional<double> album_peak;
};

// Measures loudness as in ITU-R BS.1770, which ReplayGain 2 is based on. Low notes
// count for less than high ones, and silent and quiet passages are left out.
class LoudnessMeter
{
public:
    LoudnessMeter(uint32_t sample_rate, uint32_t channels);

    // Takes interleaved samples, in pieces of any size
    void add(std::span<const float> samples);
    // The loudness of everything so far; nothing if it is silent
    std::optional<Loudness> result() const;

private:
    struct Filter
    {
        double b0, b1, b2, a1, a2;
    };
    struct ChannelState
    {
        std::array<double, 2> shelf{};
        std::array<double, 2> high_pass{};
    };

    static double Run(const Filter &filter, std::array<double, 2> &state, double sample);

    Filter shelf_{};
    Filter high_pass_{};
    std::vector<ChannelState> channels_;
    size_t step_frames_;        // in a tenth of a second
    size_t frames_in_step_ = 0; // so far
    double step_sum_ = 0.0;
    std::vector<double> steps_; // the energy in each tenth of a second
    double peak_ = 0.0;
};

// From the ReplayGain tags; nothing if there is none for the track
std::optional<Loudness> ReadLoudnessTags(const std::string &path);

// Decodes the whole file. Returns nothing if it can't be read, is silent, or when
// asked to stop.
std::optional<Loudness> MeasureLoudness(const std::string &path, const std::stop_token &stop);

#endif // LOUDNESS_H
