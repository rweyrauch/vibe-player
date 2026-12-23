/*
 * vibe-player
 * common/src/player.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

// Include stb_vorbis before miniaudio to enable OGG support
#include "extras/stb_vorbis.c"
// stb_vorbis leaves these one-letter macros defined; they break later headers (spdlog)
#undef L
#undef C
#undef R

#define MINIAUDIO_IMPLEMENTATION
#include "player.h"
#include "text_util.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <spdlog/spdlog.h>

void AudioPlayer::DataCallback(ma_device *pDevice, void *pOutput, const void *pInput, ma_uint32 frameCount)
{
    AudioPlayer *pPlayer = (AudioPlayer *)pDevice->pUserData;
    if (pPlayer == nullptr || !pPlayer->decoder_initialized_)
    {
        return;
    }

    const size_t bufferBytes = frameCount * ma_get_bytes_per_frame(pDevice->playback.format, pDevice->playback.channels);

    // If paused, output silence
    if (pPlayer->paused_)
    {
        memset(pOutput, 0, bufferBytes);
        return;
    }

    // The caller's thread holds the lock only briefly (to seek); never wait for it
    // here, as blocking the audio thread causes dropouts. Skip this buffer instead.
    std::unique_lock<std::mutex> lock(pPlayer->decoder_mutex_, std::try_to_lock);
    if (!lock.owns_lock())
    {
        memset(pOutput, 0, bufferBytes);
        return;
    }

    // Decode frames with volume control
    ma_uint64 framesRead = 0;
    ma_decoder_read_pcm_frames(&pPlayer->decoder_, pOutput, frameCount, &framesRead);
    pPlayer->position_frames_ += framesRead;
    lock.unlock();

    // Apply volume
    const float volume = pPlayer->volume_;
    if (volume < 1.0f)
    {
        float *pSamples = (float *)pOutput;
        ma_uint64 sampleCount = framesRead * pDevice->playback.channels;
        for (ma_uint64 i = 0; i < sampleCount; ++i)
        {
            pSamples[i] *= volume;
        }
    }

    // If we read fewer frames than requested, we've reached the end
    if (framesRead < frameCount)
    {
        pPlayer->playing_ = false;
        pPlayer->finished_ = true;
    }

    (void)pInput; // Unused
}

AudioPlayer::AudioPlayer()
{
    memset(&decoder_, 0, sizeof(decoder_));
    memset(&device_, 0, sizeof(device_));
}

AudioPlayer::~AudioPlayer()
{
    cleanup();
}

bool AudioPlayer::loadFile(const std::string &filename)
{
    cleanup();
    finished_ = false;

    // Initialize decoder
    ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 0, 0);
    ma_result result = ma_decoder_init_file(filename.c_str(), &decoderConfig, &decoder_);

    if (result != MA_SUCCESS)
    {
        spdlog::error("Can't load audio file {}: {}", SafeText(filename), ma_result_description(result));
        return false;
    }

    decoder_initialized_ = true;
    sample_rate_ = decoder_.outputSampleRate;
    position_frames_ = 0;

    // Get duration
    ma_uint64 lengthInFrames;
    result = ma_decoder_get_length_in_pcm_frames(&decoder_, &lengthInFrames);
    if (result == MA_SUCCESS && sample_rate_ > 0)
    {
        length_frames_ = lengthInFrames;
        duration_ms_ = static_cast<int64_t>((lengthInFrames * 1000 + sample_rate_ / 2) / sample_rate_);
    }
    else
    {
        length_frames_ = 0;
        duration_ms_ = 0;
    }

    // Initialize device
    ma_device_config deviceConfig = ma_device_config_init(ma_device_type_playback);
    deviceConfig.playback.format = decoder_.outputFormat;
    deviceConfig.playback.channels = decoder_.outputChannels;
    deviceConfig.sampleRate = decoder_.outputSampleRate;
    deviceConfig.dataCallback = DataCallback;
    deviceConfig.pUserData = this;

    result = ma_device_init(NULL, &deviceConfig, &device_);
    if (result != MA_SUCCESS)
    {
        spdlog::error("Can't initialize audio device: {}", ma_result_description(result));
        ma_decoder_uninit(&decoder_);
        decoder_initialized_ = false;
        return false;
    }

    device_initialized_ = true;

    return true;
}

void AudioPlayer::play()
{
    if (!decoder_initialized_ || !device_initialized_)
    {
        spdlog::warn("play(): no audio file loaded");
        return;
    }

    if (paused_)
    {
        // Resume from pause - decoder cursor is already at correct position
        paused_ = false;
        playing_ = true;
    }
    else if (!playing_)
    {
        // Start playback
        ma_result result = ma_device_start(&device_);
        if (result != MA_SUCCESS)
        {
            spdlog::error("Can't start playback: {}", ma_result_description(result));
            return;
        }

        playing_ = true;
        paused_ = false;
    }
}

void AudioPlayer::pause()
{
    if (playing_ && !paused_)
    {
        paused_ = true;
    }
}

void AudioPlayer::stop()
{
    if (playing_ || paused_)
    {
        if (device_initialized_)
        {
            ma_device_stop(&device_);
        }

        // Reset decoder to beginning (the device is stopped, but lock anyway so
        // every decoder access from this thread follows the same rule)
        if (decoder_initialized_)
        {
            std::lock_guard<std::mutex> lock(decoder_mutex_);
            if (ma_decoder_seek_to_pcm_frame(&decoder_, 0) == MA_SUCCESS)
            {
                position_frames_ = 0;
            }
        }

        playing_ = false;
        paused_ = false;
    }
    finished_ = false; // A stopped track has not finished
}

bool AudioPlayer::isPlaying() const
{
    return playing_ && !paused_ && device_initialized_ && ma_device_is_started(&device_);
}

bool AudioPlayer::isPaused() const
{
    return paused_;
}

bool AudioPlayer::hasFinished() const
{
    return finished_;
}

void AudioPlayer::setVolume(float vol)
{
    volume_ = std::clamp(vol, 0.0f, 1.0f);
}

float AudioPlayer::getVolume() const
{
    return volume_;
}

int64_t AudioPlayer::getPosition() const
{
    if (!decoder_initialized_ || sample_rate_ == 0)
    {
        return 0;
    }

    // Read the position the audio thread keeps, rather than querying the decoder
    // while the audio thread may be using it
    return static_cast<int64_t>((position_frames_.load() * 1000 + sample_rate_ / 2) / sample_rate_);
}

int64_t AudioPlayer::getDuration() const
{
    return duration_ms_;
}

void AudioPlayer::seek(int64_t position)
{
    if (!decoder_initialized_)
    {
        return;
    }

    // Convert in frames, not whole seconds, so a seek lands where it was asked
    // to. A seek past the end goes to the end, which finishes the track.
    ma_uint64 targetFrame = (static_cast<ma_uint64>(std::max<int64_t>(0, position)) * sample_rate_ + 500) / 1000;
    if (length_frames_ > 0)
    {
        targetFrame = std::min(targetFrame, length_frames_);
    }
    ma_result result;
    {
        std::lock_guard<std::mutex> lock(decoder_mutex_);
        result = ma_decoder_seek_to_pcm_frame(&decoder_, targetFrame);
        if (result == MA_SUCCESS)
        {
            position_frames_ = targetFrame;
        }
    }

    if (result != MA_SUCCESS)
    {
        spdlog::warn("Seek to {} ms failed: {}", position, ma_result_description(result));
    }
}

void AudioPlayer::cleanup()
{
    stop();

    if (device_initialized_)
    {
        ma_device_uninit(&device_);
        device_initialized_ = false;
    }

    if (decoder_initialized_)
    {
        ma_decoder_uninit(&decoder_);
        decoder_initialized_ = false;
    }

    duration_ms_ = 0;
    sample_rate_ = 0;
    length_frames_ = 0;
    position_frames_ = 0;
}
