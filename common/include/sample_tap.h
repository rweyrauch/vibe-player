/*
 * vibe-player
 * common/include/sample_tap.h
 *
 * Lets another thread look at the audio that was played last.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef SAMPLE_TAP_H
#define SAMPLE_TAP_H

#include <array>
#include <atomic>
#include <cstddef>
#include <span>

// write() is for the audio thread, and latest() for one other thread. Neither
// ever waits for the other. The samples are atomic only so that both may use them
// at once: that costs nothing on the audio thread.
class SampleTap
{
public:
    // Adds interleaved samples, mixed down to one channel
    void write(const float *samples, size_t frames, size_t channels);

    // Fills output with the last samples written, oldest first, with silence in
    // front if there haven't been that many. At most kCapacity / 2: the rest is
    // room for what is written meanwhile.
    void latest(std::span<float> output) const;

    static constexpr size_t kCapacity = 16384; // a power of 2, so positions can wrap around

private:
    std::array<std::atomic<float>, kCapacity> ring_{};
    std::atomic<size_t> written_{0};
};

#endif // SAMPLE_TAP_H
