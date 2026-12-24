/*
 * vibe-player
 * list/src/ai_backend_claude.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef AI_BACKEND_CLAUDE_H
#define AI_BACKEND_CLAUDE_H

#include "ai_backend.h"
#include "api_usage.h"
#include "library_search.h"
#include <string>
#include <nlohmann/json.hpp>

// Model presets for easy selection
enum class ClaudeModel
{
    FAST,     // Claude Haiku 5.5 - Fastest and cheapest
    BALANCED, // Claude Sonnet 5.5 - Good balance of speed and quality
    BEST      // Claude Opus 5.5 - Highest quality
};

class ClaudeBackend : public AIBackend
{
public:
    explicit ClaudeBackend(std::string api_key, ClaudeModel model = ClaudeModel::FAST);
    explicit ClaudeBackend(std::string api_key, std::string model_id);

    std::optional<std::vector<std::string>> generate(
        const std::string &user_prompt,
        const std::vector<TrackMetadata> &library_metadata,
        StreamCallback stream_callback = nullptr,
        bool verbose = false,
        const TrackMetadata* like = nullptr) override;

    std::string name() const override { return "Claude API (" + model_ + ")"; }
    bool validate(std::string &error_message) const override;
    bool costsMoney() const override { return true; }

    // Helper to convert model enum to model ID string
    static std::string getModelId(ClaudeModel model);

    // Helper to parse model string to enum
    static ClaudeModel parseModelPreset(const std::string &preset);

private:
    std::string api_key_;
    std::string model_;
    static constexpr const char *API_ENDPOINT = "api.anthropic.com";
    static constexpr const char *API_VERSION = "2023-06-01";

    // generate(), adding the tokens of each request to the meter
    std::optional<std::vector<std::string>> runToolLoop(
        const std::string& user_prompt,
        const std::vector<TrackMetadata>& library_metadata,
        const TrackMetadata* like,
        UsageMeter& meter) const;

    // Tool use support
    nlohmann::json buildToolDefinitions() const;
};

#endif // AI_BACKEND_CLAUDE_H
