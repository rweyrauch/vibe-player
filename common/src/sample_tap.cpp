/*
 * vibe-player
 * common/src/sample_tap.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "sample_tap.h"

static_assert(std::atomic<float>::is_always_lock_free && std::atomic<size_t>::is_always_lock_free);

void SampleTap::write(const float *samples, size_t frames, size_t channels)
{
    if (channels == 0)
    {
        return;
    }
    const size_t start = written_.load(std::memory_order_relaxed);
    for (size_t frame = 0; frame < frames; ++frame)
    {
        float sum = 0.0f;
        for (size_t channel = 0; channel < channels; ++channel)
        {
            sum += samples[frame * channels + channel];
        }
        ring_[(start + frame) % kCapacity].store(sum / static_cast<float>(channels), std::memory_order_relaxed);
    }
    written_.store(start + frames, std::memory_order_release);
}

void SampleTap::latest(std::span<float> output) const
{
    // Places never written to hold silence
    const size_t start = written_.load(std::memory_order_acquire) - output.size();
    for (size_t i = 0; i < output.size(); ++i)
    {
        output[i] = ring_[(start + i) % kCapacity].load(std::memory_order_relaxed);
    }
}
