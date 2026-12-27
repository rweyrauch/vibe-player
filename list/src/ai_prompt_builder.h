/*
 * vibe-player
 * list/src/ai_prompt_builder.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef AI_PROMPT_BUILDER_H
#define AI_PROMPT_BUILDER_H

#include "metadata.h"
#include "reporter.h"
#include "variety.h"
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

struct PromptConfig
{
    size_t max_tracks_in_prompt = 1500; // Adjust based on backend capabilities
    bool include_artist = true;
    bool include_album = true;
    bool include_genre = true;
    bool include_year = true;
    size_t track_count = 0; // How many to ask for; 0 leaves it to the model
    VarietyRules variety;
    // The playlist to change as the request asks, as places in the library; empty
    // for a new one. These tracks are shown on top of max_tracks_in_prompt.
    std::vector<size_t> current;
    std::vector<size_t> pinned; // those of them to keep in any case
};

class AIPromptBuilder
{
public:
    // --- Tool-search backends (Claude, ChatGPT) ---

    // Stable instructions for the system prompt (Claude "system", OpenAI "instructions").
    // Contains no per-request data, so it can be cached across requests.
    // With reasons, asks for one for each track.
    static std::string toolSearchInstructions(bool reasons = false);

    // First user message: the library size and the user's request, the track to
    // find more like, or both. With a track_count, asks for that many tracks,
    // and with rules for variety, to keep to them.
    static std::string toolSearchUserMessage(const std::string &user_request, size_t library_size,
                                             const TrackMetadata *like = nullptr, size_t track_count = 0,
                                             const VarietyRules &variety = {});

    // The same for changing a playlist as the request asks. current has the places
    // of its tracks in the library, in play order, and pinned those to keep in any case.
    static std::string toolSearchRefineMessage(const std::string &user_request,
                                               const std::vector<TrackMetadata> &library,
                                               const std::vector<size_t> &current,
                                               const std::vector<size_t> &pinned = {}, size_t track_count = 0,
                                               const VarietyRules &variety = {});

    // JSON Schema for the final answer: {"tracks": [library indices in play order]},
    // or with reasons {"tracks": [{"index": 1, "reason": "..."}, ...]}
    static nlohmann::json playlistSchema(bool reasons = false);

    // Parses the final answer into 0-based library indices, as strings.
    // Accepts {"tracks": [...]} or a bare JSON array anywhere in the text.
    // Drops out-of-range and duplicate indices, keeping the first occurrence.
    // Tracks can come with reasons or without; those go in reasons, by index.
    static std::vector<std::string> parsePlaylistIndices(const std::string &response_text, size_t library_size,
                                                         std::unordered_map<size_t, std::string> *reasons = nullptr);

    // A one-line description of an API error response for the terminal: the
    // "error.message" both Anthropic and OpenAI send, made safe to print and
    // shortened; empty if the body has none. Log the full body separately.
    static std::string describeApiError(const std::string &response_body);

    // --- Prompt-only backends (llama.cpp) ---

    // Build prompt and return sampled indices
    // For large libraries, randomly samples up to max_tracks_in_prompt tracks
    // With like, asks for more like that track, and shows the ones closest to it.
    // sampled_indices_out will contain the indices of tracks included in the prompt
    static std::string buildPrompt(
        const std::string &user_request,
        const std::vector<TrackMetadata> &library_metadata,
        std::vector<size_t> &sampled_indices_out,
        const PromptConfig &config = PromptConfig{},
        const TrackMetadata *like = nullptr);

    // Parse response looking for JSON array (e.g., [1, 5, 12, ...])
    // Maps 1-based indices from AI response to original library indices via sampled_indices
    // Returns vector of string indices for consistency with existing API
    static std::vector<std::string> parseJsonResponse(
        const std::string &response_text,
        const std::vector<size_t> &sampled_indices,
        const Reporter &reporter = Reporter());
};

#endif // AI_PROMPT_BUILDER_H
