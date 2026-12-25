/*
 * vibe-player
 * common/src/loudness.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "loudness.h"

#include "miniaudio.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <numbers>
#include <sstream>

#include <fileref.h>
#include <tpropertymap.h>

namespace
{
constexpr double kTagReference = -18.0; // the loudness that a ReplayGain of 0 dB stands for

double ToLufs(double energy)
{
    return -0.691 + 10.0 * std::log10(energy);
}

double ToEnergy(double lufs)
{
    return std::pow(10.0, (lufs + 0.691) / 10.0);
}

// The number at the start of a tag such as "-7.25 dB"
std::optional<double> TagNumber(const TagLib::PropertyMap &tags, const char *name, double lowest, double highest)
{
    if (!tags.contains(name) || tags[name].isEmpty())
    {
        return std::nullopt;
    }
    std::istringstream in(tags[name].front().to8Bit(true));
    in.imbue(std::locale::classic());
    double value = 0.0;
    // The comparisons also leave out NaN
    return in >> value && value >= lowest && value <= highest ? std::optional(value) : std::nullopt;
}
} // namespace

LoudnessMeter::LoudnessMeter(uint32_t sample_rate, uint32_t channels)
    : channels_(channels), step_frames_(std::max<size_t>(1, (sample_rate + 5) / 10))
{
    // The standard only lists the filters for 48 kHz. These formulas give the same
    // ones for any rate.
    const auto tangent = [sample_rate](double frequency)
    { return std::tan(std::numbers::pi * std::min(frequency / sample_rate, 0.45)); };
    {
        const double k = tangent(1681.974450955533);
        const double q = 0.7071752369554196;
        const double high = std::pow(10.0, 3.999843853973347 / 20.0);
        const double band = std::pow(high, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;
        shelf_ = {(high + band * k / q + k * k) / a0, 2.0 * (k * k - high) / a0, (high - band * k / q + k * k) / a0,
                  2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0};
    }
    {
        const double k = tangent(38.13547087602444);
        const double q = 0.5003270373238773;
        const double a0 = 1.0 + k / q + k * k;
        high_pass_ = {1.0, -2.0, 1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0};
    }
}

double LoudnessMeter::Run(const Filter &filter, std::array<double, 2> &state, double sample)
{
    const double output = filter.b0 * sample + state[0];
    state[0] = filter.b1 * sample - filter.a1 * output + state[1];
    state[1] = filter.b2 * sample - filter.a2 * output;
    return output;
}

void LoudnessMeter::add(std::span<const float> samples)
{
    // One channel comes out of both speakers
    const double weight = channels_.size() == 1 ? 2.0 : 1.0;
    for (size_t i = 0; i + channels_.size() <= samples.size(); i += channels_.size())
    {
        for (size_t c = 0; c < channels_.size(); ++c)
        {
            // A damaged file can have anything in it, which would stay in the filters
            const float raw = samples[i + c];
            const double sample = std::isfinite(raw) ? std::clamp(raw, -100.0F, 100.0F) : 0.0;
            peak_ = std::max(peak_, std::abs(sample));
            const double heard = Run(high_pass_, channels_[c].high_pass, Run(shelf_, channels_[c].shelf, sample));
            step_sum_ += weight * heard * heard;
        }
        if (++frames_in_step_ == step_frames_)
        {
            steps_.push_back(step_sum_ / static_cast<double>(step_frames_));
            step_sum_ = 0.0;
            frames_in_step_ = 0;
        }
    }
}

std::optional<Loudness> LoudnessMeter::result() const
{
    // Blocks of 0.4 seconds that start every 0.1 seconds
    constexpr size_t kSteps = 4;
    std::vector<double> blocks;
    for (size_t i = 0; i + kSteps <= steps_.size(); ++i)
    {
        blocks.push_back((steps_[i] + steps_[i + 1] + steps_[i + 2] + steps_[i + 3]) / kSteps);
    }
    if (blocks.empty()) // Too short for one: take what there is
    {
        double sum = step_sum_;
        for (const double step : steps_)
        {
            sum += step * static_cast<double>(step_frames_);
        }
        blocks.push_back(sum / static_cast<double>(std::max<size_t>(1, steps_.size() * step_frames_ + frames_in_step_)));
    }

    const auto average_above = [&blocks](double least)
    {
        double sum = 0.0;
        size_t count = 0;
        for (const double block : blocks)
        {
            if (block > least)
            {
                sum += block;
                ++count;
            }
        }
        return count == 0 ? 0.0 : sum / static_cast<double>(count);
    };
    const double silence = ToEnergy(-70.0);
    const double all = average_above(silence);
    if (all <= 0.0)
    {
        return std::nullopt;
    }
    // Leave out what is 10 dB quieter than the rest
    return Loudness{ToLufs(average_above(std::max(silence, all / 10.0))), peak_, std::nullopt, std::nullopt};
}

std::optional<Loudness> ReadLoudnessTags(const std::string &path)
{
    const TagLib::FileRef file(path.c_str(), false);
    if (file.isNull())
    {
        return std::nullopt;
    }
    const TagLib::PropertyMap tags = file.file()->properties();
    constexpr double kMostGain = 60.0;
    constexpr double kMostPeak = 100.0;
    const std::optional<double> gain = TagNumber(tags, "REPLAYGAIN_TRACK_GAIN", -kMostGain, kMostGain);
    if (!gain)
    {
        return std::nullopt;
    }
    Loudness loudness;
    loudness.lufs = kTagReference - *gain;
    loudness.peak = TagNumber(tags, "REPLAYGAIN_TRACK_PEAK", 0.0, kMostPeak).value_or(1.0);
    if (const auto album_gain = TagNumber(tags, "REPLAYGAIN_ALBUM_GAIN", -kMostGain, kMostGain))
    {
        loudness.album_lufs = kTagReference - *album_gain;
        loudness.album_peak = TagNumber(tags, "REPLAYGAIN_ALBUM_PEAK", 0.0, kMostPeak);
    }
    return loudness;
}

std::optional<Loudness> MeasureLoudness(const std::string &path, const std::stop_token &stop)
{
    const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    ma_decoder decoder{};
    if (ma_decoder_init_file(path.c_str(), &config, &decoder) != MA_SUCCESS)
    {
        return std::nullopt;
    }
    LoudnessMeter meter(decoder.outputSampleRate, decoder.outputChannels);
    constexpr size_t kFrames = 16384;
    std::vector<float> samples(kFrames * decoder.outputChannels);
    ma_uint64 frames = 0;
    do
    {
        frames = 0;
        ma_decoder_read_pcm_frames(&decoder, samples.data(), kFrames, &frames);
        meter.add(std::span(samples).first(frames * decoder.outputChannels));
    } while (frames > 0 && !stop.stop_requested());
    ma_decoder_uninit(&decoder);
    return stop.stop_requested() ? std::nullopt : meter.result();
}
