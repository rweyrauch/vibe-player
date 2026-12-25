/*
 * vibe-player
 * common/src/track_stream.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

// Include stb_vorbis before miniaudio to enable OGG support
#include "extras/stb_vorbis.c" // NOLINT(bugprone-suspicious-include): a single-file library
// stb_vorbis leaves these one-letter macros defined; they break later headers (spdlog)
#undef L
#undef C
#undef R

// miniaudio is compiled here, not in player.cpp, for access to its MP3 decoder
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include "text_util.h"
#include "track_stream.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <vector>

#include <spdlog/spdlog.h>

struct TrackStream::Track
{
    size_t id = 0; // as given to queueNext()
    bool opened = false;
    ma_decoder decoder{}; // holds pointers to itself, so a Track can't be moved
    uint64_t start = 0;   // first frame to play
    uint64_t end = UINT64_MAX; // frame to stop before; UINT64_MAX if the length is unknown

    Track() = default;
    ~Track()
    {
        if (opened)
            ma_decoder_uninit(&decoder);
    }
    Track(const Track &) = delete;
    Track &operator=(const Track &) = delete;

    int64_t durationMs() const
    {
        const uint64_t rate = decoder.outputSampleRate;
        return end == UINT64_MAX || rate == 0 ? 0 : static_cast<int64_t>(((end - start) * 1000 + rate / 2) / rate);
    }
};

namespace
{
    // An MP3 file is longer than the music in it: encoders add silence at both
    // ends. Most write down how much, and the decoder leaves it out. For files that
    // don't say, the functions below work it out, or tracks would not join up.

    constexpr uint64_t kMp3Delay = 1105;   // silence at the start with nearly every encoder (576 + 529)
    constexpr uint64_t kMp3MaxPadding = 3000; // most silence to expect at the end
    constexpr uint64_t kCdSector = 588;    // tracks from a CD are a whole number of sectors long
    constexpr float kSilence = 0.0005F;    // -66 dB
    constexpr float kEdge = 6.0F;          // how much louder the music is than the added silence

    // The average level of the frames from begin up to end
    float Loudness(const std::vector<float> &samples, uint32_t channels, uint64_t begin, uint64_t end)
    {
        double sum = 0.0;
        for (uint64_t i = begin * channels; i < end * channels; ++i)
            sum += static_cast<double>(samples[i]) * samples[i];
        return static_cast<float>(std::sqrt(sum / static_cast<double>(std::max<uint64_t>(1, (end - begin) * channels))));
    }

    std::vector<float> ReadFrames(ma_decoder &decoder, uint64_t count)
    {
        std::vector<float> samples(count * decoder.outputChannels);
        ma_uint64 frames = 0;
        ma_decoder_read_pcm_frames(&decoder, samples.data(), count, &frames);
        samples.resize(frames * decoder.outputChannels);
        return samples;
    }

    bool IsMp3WithoutDelayInfo(const ma_decoder &decoder)
    {
        if (decoder.pBackendVTable != &g_ma_decoding_backend_vtable_mp3)
            return false;
        const auto *mp3 = static_cast<const ma_mp3 *>(decoder.pBackend);
        return mp3->dr.delayInPCMFrames == 0 && mp3->dr.paddingInPCMFrames == 0;
    }

    // The first frame of music: after the usual delay, if that is silent
    uint64_t FindMp3Start(ma_decoder &decoder)
    {
        const uint32_t channels = decoder.outputChannels;
        const std::vector<float> samples = ReadFrames(decoder, 2 * kMp3Delay);
        if (samples.size() < 2 * kMp3Delay * channels)
            return 0;
        const float added = Loudness(samples, channels, 0, 1024);
        const float music = Loudness(samples, channels, kMp3Delay, 2 * kMp3Delay);
        return added < kSilence || added * kEdge < music ? kMp3Delay : 0;
    }

    // The frame after the last one of music: where the sound stops short near the
    // end of the file. Returns length if it doesn't.
    uint64_t FindMp3End(const std::string &filename, const ma_decoder &decoder, uint64_t start, uint64_t length)
    {
        // Decode just the last part of the file, as MP3 files are slow to seek in
        constexpr std::streamoff kMaxTailBytes = 32768;
        std::ifstream in(filename, std::ios::binary | std::ios::ate);
        const std::streamoff size = in ? static_cast<std::streamoff>(in.tellg()) : 0;
        const std::streamoff tail_bytes = std::min(size, kMaxTailBytes);
        std::vector<char> bytes(static_cast<size_t>(tail_bytes));
        in.seekg(size - tail_bytes);
        if (bytes.empty() || !in.read(bytes.data(), tail_bytes))
            return length;

        const uint32_t channels = decoder.outputChannels;
        ma_decoder_config config = ma_decoder_config_init(ma_format_f32, channels, decoder.outputSampleRate);
        config.encodingFormat = ma_encoding_format_mp3;
        ma_decoder tail_decoder{};
        if (ma_decoder_init_memory(bytes.data(), bytes.size(), &config, &tail_decoder) != MA_SUCCESS)
            return length;
        const std::vector<float> samples = ReadFrames(tail_decoder, static_cast<uint64_t>(kMaxTailBytes) * 8);
        ma_decoder_uninit(&tail_decoder);

        constexpr uint64_t kBefore = 256; // frames to compare on either side
        constexpr uint64_t kAfter = 128;
        const uint64_t count = samples.size() / channels;
        if (count < kMp3MaxPadding + kBefore || length < count)
            return length;

        // offset is the frame that samples starts at
        const uint64_t offset = length - count;
        const uint64_t step = decoder.outputSampleRate == 44100 ? kCdSector : 32;
        uint64_t end = length;
        float best = kEdge;
        for (uint64_t frame = start + ((length - start) / step) * step; frame + kMp3MaxPadding >= length; frame -= step)
        {
            const uint64_t i = frame - offset;
            if (i + kAfter > count)
                continue;
            const float before = Loudness(samples, channels, i - kBefore, i);
            const float after = std::max(Loudness(samples, channels, i, i + kAfter), Loudness(samples, channels, i, count));
            const float edge = before / std::max(after, 0.00001F);
            if (before > kSilence && edge > best)
            {
                best = edge;
                end = frame;
            }
        }
        return end;
    }
} // namespace

TrackStream::TrackStream() = default;

TrackStream::~TrackStream() = default;

std::unique_ptr<TrackStream::Track> TrackStream::OpenTrack(const std::string &filename)
{
    auto track = std::make_unique<Track>();
    const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    const ma_result result = ma_decoder_init_file(filename.c_str(), &config, &track->decoder);
    if (result != MA_SUCCESS)
    {
        spdlog::error("Can't load audio file {}: {}", SafeText(filename), ma_result_description(result));
        return nullptr;
    }
    track->opened = true;

    ma_uint64 length = 0;
    if (ma_decoder_get_length_in_pcm_frames(&track->decoder, &length) == MA_SUCCESS && length > 0)
    {
        track->end = length;
        if (IsMp3WithoutDelayInfo(track->decoder))
        {
            track->start = FindMp3Start(track->decoder);
            track->end = FindMp3End(filename, track->decoder, track->start, length);
            spdlog::debug("{}: leaving out {} frames at the start and {} at the end", SafeText(filename),
                          track->start, length - track->end);
            if (ma_decoder_seek_to_pcm_frame(&track->decoder, track->start) != MA_SUCCESS)
            {
                spdlog::error("Can't go to the start of {}", SafeText(filename));
                return nullptr;
            }
        }
    }
    return track;
}

bool TrackStream::open(const std::string &filename)
{
    close();
    current_ = OpenTrack(filename);
    if (!current_)
        return false;
    sample_rate_ = current_->decoder.outputSampleRate;
    channels_ = current_->decoder.outputChannels;
    duration_ms_ = current_->durationMs();
    return true;
}

void TrackStream::close()
{
    current_.reset();
    next_.reset();
    previous_.reset();
    advanced_ = false;
    next_id_.reset();
    finished_ = false;
    position_frames_ = 0;
    duration_ms_ = 0;
    gain_ = 1.0F;
    next_gain_ = 1.0F;
    level_ = 1.0F;
    sample_rate_ = 0;
    channels_ = 0;
}

bool TrackStream::queueNext(const std::string &filename, size_t id)
{
    if (!isOpen())
        return false;
    if (next_id_ == id)
        return next_accepted_;

    auto track = OpenTrack(filename);
    if (track && (track->decoder.outputSampleRate != sample_rate_ || track->decoder.outputChannels != channels_))
        track.reset();
    if (track)
        track->id = id;

    const std::lock_guard<std::mutex> lock(mutex_);
    // If the track queued before has just taken over, takeAdvance() comes first
    if (previous_)
        return false;
    next_.swap(track); // The old one is freed after the lock is released
    next_id_ = id;
    next_accepted_ = next_ != nullptr;
    return next_accepted_;
}

void TrackStream::clearNext()
{
    if (!next_id_)
        return;
    std::unique_ptr<Track> dropped; // Freed after the lock is released
    const std::lock_guard<std::mutex> lock(mutex_);
    dropped = std::move(next_);
    next_id_.reset();
}

std::optional<size_t> TrackStream::takeAdvance()
{
    if (!advanced_)
        return std::nullopt;
    std::unique_ptr<Track> played; // Freed after the lock is released
    const std::lock_guard<std::mutex> lock(mutex_);
    played = std::move(previous_);
    advanced_ = false;
    next_id_.reset();
    return current_->id;
}

void TrackStream::setGain(float gain)
{
    if (gain == gain_)
        return;
    const std::lock_guard<std::mutex> lock(mutex_);
    // If the queued track has just taken over, this is for the one before
    if (previous_)
        return;
    gain_ = gain;
    if (position_frames_ == 0)
        level_ = gain;
}

void TrackStream::applyGain(float *samples, uint64_t frames)
{
    const float gain = gain_;
    if (gain == 1.0F && level_ == 1.0F)
        return;
    // From silence to full volume would take two seconds
    const float step = 0.5F / static_cast<float>(sample_rate_);
    for (uint64_t i = 0; i < frames; ++i)
    {
        level_ += std::clamp(gain - level_, -step, step);
        for (uint32_t c = 0; c < channels_; ++c)
            samples[i * channels_ + c] *= level_;
    }
}

uint32_t TrackStream::read(float *output, uint32_t frame_count)
{
    const std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock() || !current_ || finished_)
        return 0;

    uint32_t total = 0;
    while (total < frame_count)
    {
        const uint64_t track_length = current_->end - current_->start;
        const uint64_t left = track_length - std::min(position_frames_.load(), track_length);
        const uint64_t wanted = std::min<uint64_t>(frame_count - total, left);
        ma_uint64 frames = 0;
        if (wanted > 0)
        {
            float *samples = output + static_cast<size_t>(total) * channels_;
            ma_decoder_read_pcm_frames(&current_->decoder, samples, wanted, &frames);
            applyGain(samples, frames);
            position_frames_ += frames;
            total += static_cast<uint32_t>(frames);
        }
        if (wanted > 0 && frames == wanted)
            continue;

        // The end of the track
        if (!next_)
        {
            finished_ = true;
            break;
        }
        if (previous_)
            break; // takeAdvance() hasn't been called yet since the last change; wait for it
        previous_ = std::move(current_);
        current_ = std::move(next_);
        position_frames_ = 0;
        duration_ms_ = current_->durationMs();
        gain_ = next_gain_.load();
        level_ = gain_;
        advanced_ = true;
    }
    return total;
}

bool TrackStream::seekToFrame(uint64_t frame)
{
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!current_)
        return false;
    const uint64_t target = std::min(current_->end, current_->start + frame);
    const ma_result result = ma_decoder_seek_to_pcm_frame(&current_->decoder, target);
    if (result != MA_SUCCESS)
    {
        spdlog::warn("Seek to frame {} failed: {}", frame, ma_result_description(result));
        return false;
    }
    position_frames_ = target - current_->start;
    return true;
}

bool TrackStream::seek(int64_t position_ms)
{
    // Convert in frames, not whole seconds, so a seek lands where it was asked to
    return seekToFrame((static_cast<uint64_t>(std::max<int64_t>(0, position_ms)) * sample_rate_ + 500) / 1000);
}

bool TrackStream::rewind()
{
    finished_ = false;
    return seekToFrame(0);
}

int64_t TrackStream::position() const
{
    if (sample_rate_ == 0)
        return 0;
    return static_cast<int64_t>((position_frames_ * 1000 + sample_rate_ / 2) / sample_rate_);
}

int64_t TrackStream::duration() const
{
    return duration_ms_;
}
