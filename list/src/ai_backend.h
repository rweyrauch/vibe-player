/*
 * vibe-player
 * list/src/ai_backend.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef AI_BACKEND_H
#define AI_BACKEND_H

#include "api_usage.h"
#include "metadata.h"
#include "reporter.h"
#include "variety.h"
#include <stop_token>
#include <string>
#include <vector>
#include <optional>
#include <functional>
#include <utility>

// Callback for streaming progress: (text_chunk, is_final)
// When is_final is false, text_chunk contains incremental tokens
// When is_final is true, text_chunk contains the complete response
using StreamCallback = std::function<void(const std::string &, bool)>;

// Abstract base class for AI backends
class AIBackend
{
public:
    virtual ~AIBackend() = default;

    // Generate playlist from prompt, from a track to find more like, or from both
    // (the prompt then says what else to look for, and may be empty)
    // Returns vector of track indices (as strings for consistency with current API)
    virtual std::optional<std::vector<std::string>> generate(
        const std::string &user_prompt,
        const std::vector<TrackMetadata> &library_metadata,
        StreamCallback stream_callback = nullptr,
        bool verbose = false,
        const TrackMetadata *like = nullptr) = 0;

    // Asks for about this many tracks, instead of leaving it to the backend. The
    // result can still have more or fewer.
    void setTrackCount(size_t count) { track_count_ = count; }

    // Asks for a playlist that keeps to these rules. The result might still not.
    void setVariety(const VarietyRules &rules) { variety_ = rules; }

    // Has generate() change this playlist as the prompt asks, instead of making a new
    // one. These are places in the library it gets, in play order; none for a new one.
    void setCurrentPlaylist(std::vector<size_t> tracks) { current_ = std::move(tracks); }

    // Asks to keep these tracks of the current playlist. The result might still not.
    void setPinned(std::vector<size_t> tracks) { pinned_ = std::move(tracks); }

    // Whether it understands a prompt that says what to change
    virtual bool canRefine() const { return true; }

    // Where to send messages for the user, instead of to stderr
    void setReporter(Reporter reporter) { reporter_ = std::move(reporter); }

    // Has generate() end early, without a playlist, when another thread requests it
    void setStopToken(std::stop_token stop) { stop_ = std::move(stop); }

    // Whether its requests cost money, and what they have cost since it was made
    virtual bool costsMoney() const { return false; }
    const Spending &spending() const { return spending_; }

    // Backend name for display/logging
    virtual std::string name() const = 0;

    // Validate backend is ready (model loaded, API key present, etc.)
    // Returns true if valid, false otherwise with error_message populated
    virtual bool validate(std::string &error_message) const = 0;

protected:
    size_t track_count_ = 0; // 0 if the backend decides
    VarietyRules variety_;
    std::vector<size_t> current_; // the playlist to change; empty for a new one
    std::vector<size_t> pinned_;
    Reporter reporter_;
    Spending spending_;
    std::stop_token stop_;
};

#endif // AI_BACKEND_H
