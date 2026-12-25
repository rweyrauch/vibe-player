/*
 * vibe-player
 * common/include/volume_leveler.h
 *
 * Works out how much to turn each track of a playlist up or down so that all sound
 * equally loud. Tracks of one album that follow each other are changed by the same
 * amount, so that its quiet songs stay quiet.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef VOLUME_LEVELER_H
#define VOLUME_LEVELER_H

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "loudness.h"
#include "playlist.h"

// Tracks are looked up in a thread of its own: most files have no ReplayGain tags,
// and measuring one takes a moment. What was measured is kept in a file.
// Everything here is for one thread, usually that of the player.
class VolumeLeveler
{
public:
    // cache_file is for the measurements; ~/.cache/vibe-player/loudness if empty
    explicit VolumeLeveler(std::string cache_file = "");
    ~VolumeLeveler();
    VolumeLeveler(const VolumeLeveler &) = delete;
    VolumeLeveler &operator=(const VolumeLeveler &) = delete;

    // Has the loudness of these tracks looked up, instead of those asked for before:
    // the first one and the rest of its album, then the next one and its album
    void prepare(const Playlist &playlist, size_t index, std::optional<size_t> next);
    // Waits until all of that is known, but no longer than this
    void wait(std::chrono::milliseconds longest);

    // What to multiply the track's samples by. Until its loudness is known this is a
    // guess, and it can change a little while the rest of the album is looked up.
    float gain(const Playlist &playlist, size_t index) const;

private:
    // The loudness in the file, and the modification time it was measured at
    struct Measured
    {
        int64_t mtime = 0;
        Loudness loudness;
    };

    void work(const std::stop_token &stop);
    void readCache();
    std::optional<Loudness> lookUp(const std::string &path, const std::stop_token &stop);

    std::string cache_file_;
    std::unordered_map<std::string, Measured> cache_; // only used by the thread

    mutable std::mutex mutex_; // guards what follows; held only briefly
    std::condition_variable_any changed_;
    std::vector<std::string> wanted_; // still to look up, the most urgent first
    std::unordered_map<std::string, std::optional<Loudness>> known_; // empty: can't be measured
    std::stop_source stop_measuring_; // the file being measured, once it isn't wanted any more
    std::string measuring_;

    std::jthread thread_; // last, so that it starts after and ends before the rest
};

#endif // VOLUME_LEVELER_H
