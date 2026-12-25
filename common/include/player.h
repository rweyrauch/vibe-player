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
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "miniaudio.h"
#include "sample_tap.h"
#include "track_stream.h"

class VolumeLeveler;

class AudioPlayer
{
public:
    AudioPlayer() = default;
    ~AudioPlayer();
    // The audio thread holds a pointer to this object, so it can't be copied or moved
    AudioPlayer(const AudioPlayer &) = delete;
    AudioPlayer &operator=(const AudioPlayer &) = delete;

    bool loadFile(const std::string &filename);
    // Has the file play right after the current track, without a gap, if the two
    // have the same audio format. See TrackStream.
    bool queueNext(const std::string &filename, size_t id) { return stream_.queueNext(filename, id); }
    void clearNext() { stream_.clearNext(); }
    // Returns the queued file's id, once, after playback has gone on to it
    std::optional<size_t> takeAdvance() { return stream_.takeAdvance(); }
    // For the current and the queued track, apart from the volume. See TrackStream.
    void setGain(float gain) { stream_.setGain(gain); }
    void setNextGain(float gain) { stream_.setNextGain(gain); }
    // Has the functions in playback.h set these, so that all tracks sound equally
    // loud. It must outlive the player; without one they leave the tracks as they are.
    void setLeveler(VolumeLeveler *leveler) { leveler_ = leveler; }
    VolumeLeveler *leveler() const { return leveler_; }
    void play();
    void pause();
    void stop();
    bool isPlaying() const;
    bool isPaused() const;
    bool hasFinished() const; // true once the track has played to its end, with none queued
    void setVolume(float volume); // 0.0 to 1.0
    float getVolume() const;
    void seek(int64_t position); // position in milliseconds
    int64_t getPosition() const; // position in milliseconds
    int64_t getDuration() const; // duration in milliseconds
    // The last samples played, in one channel and before the volume is applied.
    // See SampleTap.
    void latestSamples(std::span<float> output) const { tap_.latest(output); }
    uint32_t sampleRate() const { return stream_.sampleRate(); }
    void cleanup();

private:
    // Threading: DataCallback runs on miniaudio's audio thread while the device
    // is started; everything else runs on the caller's thread.
    // - stream_ says what may be called from which thread. It is opened and closed
    //   only while the device is uninitialized (no callback running).
    // - tap_ takes the samples from the callback to the other thread.
    // - Other state the callback reads or writes is atomic.
    TrackStream stream_;
    SampleTap tap_;
    VolumeLeveler *leveler_ = nullptr;
    ma_device device_{};
    bool device_initialized_ = false;
    std::atomic<bool> playing_{false};
    std::atomic<bool> paused_{false};
    std::atomic<float> volume_{0.25f}; // volume level (0.0 to 1.0)

    static void DataCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount);
};

#endif // PLAYER_H
