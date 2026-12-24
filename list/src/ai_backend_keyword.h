/*
 * vibe-player
 * list/src/ai_backend_keyword.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef AI_BACKEND_KEYWORD_H
#define AI_BACKEND_KEYWORD_H

#include "ai_backend.h"
#include <string>
#include <vector>
#include <set>

class KeywordBackend : public AIBackend
{
public:
    KeywordBackend();

    std::optional<std::vector<std::string>> generate(
        const std::string &user_prompt,
        const std::vector<TrackMetadata> &library_metadata,
        StreamCallback stream_callback = nullptr,
        bool verbose = false,
        const TrackMetadata *like = nullptr) override;

    std::string name() const override { return "Keyword Matching"; }
    bool validate(std::string &error_message) const override;
    bool canRefine() const override { return false; } // "Slower" is only a word to it

    // Configuration
    void setMaxResults(size_t max_results) { max_results_ = max_results; }
    void setMinScore(double min_score) { min_score_ = min_score; }

private:
    struct TrackScore
    {
        size_t index = 0;
        double score = 0;
        std::string reason;
    };

    // Extract keywords from prompt
    std::set<std::string> extractKeywords(const std::string &text) const;

    // Calculate match score for a track
    double scoreTrack(
        const TrackMetadata &track,
        const std::set<std::string> &keywords,
        std::string &reason) const;

    // The playlist for a track to find more like
    std::optional<std::vector<std::string>> generateLike(
        const TrackMetadata &like,
        const std::string &user_prompt,
        const std::vector<TrackMetadata> &library_metadata) const;

    // Normalize text (lowercase, remove punctuation)
    std::string normalizeText(const std::string &text) const;

    // Check if a year keyword matches
    bool matchesYear(const std::string &keyword, const std::string &year) const;

    // The maximum number of tracks to return
    size_t maxResults() const { return track_count_ > 0 ? track_count_ : max_results_; }

    size_t max_results_ = 50; // unless setTrackCount() says otherwise
    double min_score_ = 0.0;  // Minimum score threshold
};

#endif // AI_BACKEND_KEYWORD_H
