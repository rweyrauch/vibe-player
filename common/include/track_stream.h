/*
 * vibe-player
 * common/include/track_stream.h
 *
 * The decoded audio of one track after another, without a gap in between.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TRACK_STREAM_H
#define TRACK_STREAM_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

// Threading: read() is for the audio thread. Everything else is for the thread
// that owns the object. open() and close() must not run at the same time as
// read(). read() never blocks: if the stream is busy, it returns nothing.
class TrackStream
{
public:
    TrackStream();
    ~TrackStream();
    TrackStream(const TrackStream &) = delete;
    TrackStream &operator=(const TrackStream &) = delete;

    // Starts over with this file. Logs an error and returns false if it can't be read.
    bool open(const std::string &filename);
    void close();
    bool isOpen() const { return sample_rate_ != 0; }

    // Gets the file ready to play right after the current track. That only works
    // if both have the same sample rate and number of channels. Returns whether
    // it will; a file is tried once per track, so this is cheap to call again.
    bool queueNext(const std::string &filename);

    // Returns true once after the queued track has taken over from the current one
    bool takeAdvance();

    // Reads up to frame_count frames of interleaved samples, going on to the queued
    // track when the current one ends. Returns the number of frames read.
    uint32_t read(float *output, uint32_t frame_count);

    // True once the last track has been read to its end
    bool finished() const { return finished_; }

    // Goes to a position in the current track; past its end counts as the end
    bool seek(int64_t position_ms);
    // Goes to the start of the current track, which then hasn't finished
    bool rewind();

    int64_t position() const; // in the current track, in milliseconds
    int64_t duration() const; // of the current track, in milliseconds (0 if unknown)
    uint32_t sampleRate() const { return sample_rate_; }
    uint32_t channels() const { return channels_; }

private:
    struct Track;

    static std::unique_ptr<Track> OpenTrack(const std::string &filename);
    bool seekToFrame(uint64_t frame);

    // Guards the tracks and their decoders while read() can run. Held only
    // briefly, except to seek.
    std::mutex mutex_;
    std::unique_ptr<Track> current_;
    std::unique_ptr<Track> next_;
    std::unique_ptr<Track> previous_; // played to its end; freed by takeAdvance(), not by the audio thread
    bool next_tried_ = false;         // queueNext() has been called for the current track
    std::atomic<bool> finished_{false};
    std::atomic<uint64_t> position_frames_{0};
    std::atomic<int64_t> duration_ms_{0};
    // The same for every track that follows on from the first
    uint32_t sample_rate_ = 0;
    uint32_t channels_ = 0;
};

#endif // TRACK_STREAM_H
