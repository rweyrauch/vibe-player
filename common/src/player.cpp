/*
 * vibe-player
 * common/src/player.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "player.h"

#include <algorithm>

#include <spdlog/spdlog.h>

void AudioPlayer::DataCallback(ma_device *pDevice, void *pOutput, const void *pInput, ma_uint32 frameCount)
{
    (void)pInput; // Unused
    AudioPlayer *pPlayer = (AudioPlayer *)pDevice->pUserData;
    if (pPlayer == nullptr)
    {
        return;
    }

    const size_t channels = pDevice->playback.channels;
    float *pSamples = (float *)pOutput;

    // If paused, output silence
    const ma_uint32 framesRead = pPlayer->paused_ ? 0 : pPlayer->stream_.read(pSamples, frameCount);

    pPlayer->tap_.write(pSamples, framesRead, channels);

    // Apply volume
    const float volume = pPlayer->volume_;
    if (volume < 1.0f)
    {
        for (size_t i = 0; i < framesRead * channels; ++i)
        {
            pSamples[i] *= volume;
        }
    }
    std::fill(pSamples + framesRead * channels, pSamples + frameCount * channels, 0.0f);

    if (pPlayer->stream_.finished())
    {
        pPlayer->playing_ = false;
    }
}

AudioPlayer::~AudioPlayer()
{
    cleanup();
}

bool AudioPlayer::loadFile(const std::string &filename)
{
    cleanup();
    if (!stream_.open(filename))
    {
        return false;
    }

    // Initialize device
    ma_device_config deviceConfig = ma_device_config_init(ma_device_type_playback);
    deviceConfig.playback.format = ma_format_f32;
    deviceConfig.playback.channels = stream_.channels();
    deviceConfig.sampleRate = stream_.sampleRate();
    deviceConfig.dataCallback = DataCallback;
    deviceConfig.pUserData = this;

    const ma_result result = ma_device_init(nullptr, &deviceConfig, &device_);
    if (result != MA_SUCCESS)
    {
        spdlog::error("Can't initialize audio device: {}", ma_result_description(result));
        stream_.close();
        return false;
    }

    device_initialized_ = true;

    return true;
}

void AudioPlayer::play()
{
    if (!device_initialized_)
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

        stream_.rewind();

        playing_ = false;
        paused_ = false;
    }
    else if (stream_.finished())
    {
        stream_.rewind(); // A stopped track has not finished
    }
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
    return stream_.finished();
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
    return stream_.position();
}

int64_t AudioPlayer::getDuration() const
{
    return stream_.duration();
}

void AudioPlayer::seek(int64_t position)
{
    if (stream_.isOpen())
    {
        stream_.seek(position);
    }
}

void AudioPlayer::cleanup()
{
    if (device_initialized_)
    {
        ma_device_uninit(&device_); // Stops it first
        device_initialized_ = false;
    }
    playing_ = false;
    paused_ = false;
    stream_.close();
}
