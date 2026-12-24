/*
 * vibe-player
 * common/include/player.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYER_H
#define PLAYER_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include "miniaudio.h"

class AudioPlayer
{
public:
    AudioPlayer() = default;
    ~AudioPlayer();
    // The audio thread holds a pointer to this object, so it can't be copied or moved
    AudioPlayer(const AudioPlayer &) = delete;
    AudioPlayer &operator=(const AudioPlayer &) = delete;

    bool loadFile(const std::string &filename);
    void play();
    void pause();
    void stop();
    bool isPlaying() const;
    bool isPaused() const;
    bool hasFinished() const; // true once the track has played to its end
    void setVolume(float volume); // 0.0 to 1.0
    float getVolume() const;
    void seek(int64_t position); // position in milliseconds
    int64_t getPosition() const; // position in milliseconds
    int64_t getDuration() const; // duration in milliseconds
    void cleanup();

private:
    // Threading: DataCallback runs on miniaudio's audio thread while the device
    // is started; everything else runs on the caller's thread.
    // - decoder_ is not thread-safe. While the device can run, the caller's thread
    //   touches it only with decoder_mutex_ held, and the callback only try-locks
    //   (outputting silence if busy) so the audio thread never blocks.
    // - State the callback reads or writes is atomic.
    // - decoder_initialized_, device_initialized_, sample_rate_, length_frames_
    //   and duration_ms_ change only while the device is uninitialized (no
    //   callback running).
    ma_decoder decoder_{};
    ma_device device_{};
    std::mutex decoder_mutex_;
    bool decoder_initialized_ = false;
    bool device_initialized_ = false;
    std::atomic<bool> playing_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> finished_{false};          // set by the audio thread at end of track
    std::atomic<float> volume_{0.25f};           // volume level (0.0 to 1.0)
    std::atomic<ma_uint64> position_frames_{0};  // decoder cursor, kept by the audio thread
    ma_uint32 sample_rate_ = 0;
    ma_uint64 length_frames_ = 0; // track length in frames (0 if unknown)
    int64_t duration_ms_ = 0;     // duration in milliseconds

    static void DataCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount);
};

#endif // PLAYER_H
