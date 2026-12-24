/*
 * vibe-player
 * list/src/ai_backend_chatgpt.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef AI_BACKEND_CHATGPT_H
#define AI_BACKEND_CHATGPT_H

#include "ai_backend.h"
#include "api_usage.h"
#include "library_search.h"
#include <string>
#include <nlohmann/json.hpp>

// Model presets for easy selection
enum class ChatGPTModel
{
    FAST,     // GPT-6.1 Terra - Fastest and cheapest
    BALANCED, // GPT-6.2 Sol - Good balance of speed and quality
    BEST      // GPT-6.3 Astra - Highest quality
};

class ChatGPTBackend : public AIBackend
{
public:
    explicit ChatGPTBackend(std::string api_key, ChatGPTModel model = ChatGPTModel::FAST);
    explicit ChatGPTBackend(std::string api_key, std::string model_id);

    std::optional<std::vector<std::string>> generate(
        const std::string &user_prompt,
        const std::vector<TrackMetadata> &library_metadata,
        StreamCallback stream_callback = nullptr,
        bool verbose = false,
        const TrackMetadata *like = nullptr) override;

    std::string name() const override { return "ChatGPT API (" + model_ + ")"; }
    bool validate(std::string &error_message) const override;
    bool costsMoney() const override { return true; }

    // Helper to convert model enum to model ID string
    static std::string getModelId(ChatGPTModel model);

    // Helper to parse model string to enum
    static ChatGPTModel parseModelPreset(const std::string &preset);

private:
    // Tool definitions for function calling
    // generate(), adding the tokens of each request to the meter
    std::optional<std::vector<std::string>> runToolLoop(
        const std::string &user_prompt,
        const std::vector<TrackMetadata> &library_metadata,
        const TrackMetadata *like,
        UsageMeter &meter) const;

    nlohmann::json buildToolDefinitions() const;


    std::string api_key_;
    std::string model_;
    static constexpr const char *API_ENDPOINT = "api.openai.com";
};

#endif // AI_BACKEND_CHATGPT_H
