/*
 * vibe-player
 * list/src/ai_backend_chatgpt.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_chatgpt.h"
#include "ai_prompt_builder.h"
#include "http_post.h"
#include "library_tools.h"
#include "library_search.h"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <sstream>
#include <utility>

using json = nlohmann::json;

ChatGPTBackend::ChatGPTBackend(std::string api_key, ChatGPTModel model)
    : api_key_(std::move(api_key)), model_(getModelId(model))
{
}

ChatGPTBackend::ChatGPTBackend(std::string api_key, std::string model_id)
    : api_key_(std::move(api_key)), model_(std::move(model_id))
{
}

std::string ChatGPTBackend::getModelId(ChatGPTModel model)
{
    switch (model)
    {
    case ChatGPTModel::FAST:
        return "gpt-6.1-terra";
    case ChatGPTModel::BALANCED:
        return "gpt-6.2-sol";
    case ChatGPTModel::BEST:
        return "gpt-6.3-astra";
    default:
        return "gpt-6.1-terra";
    }
}

ChatGPTModel ChatGPTBackend::parseModelPreset(const std::string &preset)
{
    std::string lower = preset;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

    if (lower == "fast" || lower == "mini" || lower == "terra")
    {
        return ChatGPTModel::FAST;
    }
    else if (lower == "balanced" || lower == "sol")
    {
        return ChatGPTModel::BALANCED;
    }
    else if (lower == "best" || lower == "astra")
    {
        return ChatGPTModel::BEST;
    }

    // Default to fast
    return ChatGPTModel::FAST;
}

bool ChatGPTBackend::validate(std::string &error_message) const
{
    if (api_key_.empty())
    {
        error_message = "OPENAI_API_KEY not set. Get a key from https://platform.openai.com/api-keys";
        return false;
    }
    return true;
}

json ChatGPTBackend::buildToolDefinitions() const
{
    // The Responses API expects function tools in flat form:
    // {"type": "function", "name": ..., "description": ..., "parameters": ...}
    json tools = json::array();
    for (const auto &spec : LibraryTools::toolSpecs())
    {
        tools.push_back({{"type", "function"},
                         {"name", spec["name"]},
                         {"description", spec["description"]},
                         {"parameters", spec["input_schema"]}});
    }
    return tools;
}

std::optional<std::vector<std::string>> ChatGPTBackend::generate(
    const std::string &user_prompt,
    const std::vector<TrackMetadata> &library_metadata,
    StreamCallback /*stream_callback*/,
    bool /*verbose*/,
    const TrackMetadata *like)
{
    UsageMeter meter(model_);
    auto playlist = runToolLoop(user_prompt, library_metadata, like, meter);
    spending_.add(meter);
    meter.report(reporter_); // Also after an error: the requests before it still cost something
    return playlist;
}

std::optional<std::vector<std::string>> ChatGPTBackend::runToolLoop(
    const std::string &user_prompt,
    const std::vector<TrackMetadata> &library_metadata,
    const TrackMetadata *like,
    UsageMeter &meter)
{

    if (library_metadata.empty())
    {
        reporter_.error("No tracks in library");
        spdlog::error("Error: No tracks in library");
        return std::nullopt;
    }

    spdlog::info("ChatGPT Backend: Generating playlist for prompt: '{}'", user_prompt);
    spdlog::info("Using tool-enabled search across {} tracks", library_metadata.size());

    // Create library search engine for the full library
    LibrarySearch search_engine(library_metadata);

    // Create HTTPS client
    const NoBrokenPipeSignal no_signal;
    httplib::SSLClient client(API_ENDPOINT);
    client.set_connection_timeout(30, 0);
    client.set_read_timeout(300, 0); // Longer timeout for function calling + reasoning

    // Set headers
    httplib::Headers headers = {
        {"Authorization", "Bearer " + api_key_}};

    // Initialize conversation (Responses API input items)
    json input_items = json::array();
    input_items.push_back({{"role", "user"},
                           {"content", current_.empty()
                                           ? AIPromptBuilder::toolSearchUserMessage(user_prompt, library_metadata.size(), like, track_count_, variety_)
                                           : AIPromptBuilder::toolSearchRefineMessage(user_prompt, library_metadata, current_, pinned_, track_count_, variety_)}});

    // Built once: the instructions and tools stay identical on every turn
    const std::string instructions = AIPromptBuilder::toolSearchInstructions(shouldGiveReasons());
    const json tools = buildToolDefinitions();

    spdlog::debug("Generating AI playlist using function calling...");

    // Function calling loop
    const int MAX_TURNS = 10;
    for (int turn = 0; turn < MAX_TURNS; turn++)
    {
        spdlog::debug("Function calling turn {}/{}", turn + 1, MAX_TURNS);

        // Build request with tools
        json request_body = {
            {"model", model_},
            {"instructions", instructions},
            {"input", input_items},
            {"tools", tools},
            {"tool_choice", "auto"},
            {"max_output_tokens", 16000}};

        spdlog::debug("Sending request to OpenAI Responses API");
        auto response = PostJson(client, "/v1/responses", headers, request_body.dump(), stop_);
        if (stop_.stop_requested())
        {
            return std::nullopt;
        }

        if (!response || response->status != 200)
        {
            if (response)
            {
                spdlog::error("OpenAI API returned status {}", response->status);
                reporter_.error("OpenAI API returned status " + std::to_string(response->status));
                if (response->status >= 400)
                {
                    spdlog::error("Error response: {}", response->body);
                    const std::string reason = AIPromptBuilder::describeApiError(response->body);
                    if (!reason.empty())
                        reporter_.error(reason);
                }
            }
            else
            {
                spdlog::error("Failed to connect to OpenAI API");
                reporter_.error("Failed to connect to OpenAI API");
            }
            return std::nullopt;
        }

        // Parse response
        json response_json;
        try
        {
            response_json = json::parse(response->body);
        }
        catch (const std::exception &e)
        {
            spdlog::error("Failed to parse API response: {}", e.what());
            reporter_.error(std::string("Failed to parse API response: ") + e.what());
            return std::nullopt;
        }

        spdlog::debug("Response: {}", response_json.dump(2));
        meter.add(OpenAiUsage(response_json));

        if (!response_json.contains("output") || !response_json["output"].is_array())
        {
            spdlog::error("No output in API response");
            reporter_.error("Invalid API response format");
            return std::nullopt;
        }

        std::string status = response_json.value("status", "");
        if (status == "incomplete")
        {
            spdlog::warn("Response incomplete: {}", response_json.value("incomplete_details", json::object()).dump());
        }

        // Replay every output item (including reasoning items) on the next turn,
        // as the Responses API requires when continuing after function calls.
        json function_outputs = json::array();
        std::string final_text;

        for (const auto &item : response_json["output"])
        {
            input_items.push_back(item);

            std::string type = item.value("type", "");
            if (type == "function_call")
            {
                std::string function_name = item.value("name", "");
                std::string call_id = item.value("call_id", "");

                json result;
                try
                {
                    json arguments = json::parse(item.value("arguments", "{}"));
                    spdlog::info("Executing function: {}", function_name);
                    result = LibraryTools::execute(function_name, arguments, search_engine);
                }
                catch (const std::exception &e)
                {
                    spdlog::error("Failed to parse function arguments: {}", e.what());
                    result = {{"error", std::string("Invalid function arguments: ") + e.what()}};
                }

                function_outputs.push_back({{"type", "function_call_output"},
                                            {"call_id", call_id},
                                            {"output", result.dump()}});
            }
            else if (type == "message" && item.contains("content"))
            {
                for (const auto &part : item["content"])
                {
                    if (part.value("type", "") == "output_text")
                    {
                        final_text += part.value("text", "");
                    }
                }
            }
        }

        if (!function_outputs.empty())
        {
            spdlog::info("ChatGPT is using functions to search the library...");
            for (auto &out : function_outputs)
            {
                input_items.push_back(std::move(out));
            }
            continue; // Continue the loop
        }

        // No function calls - this should be the final answer
        spdlog::debug("Final response text: {}", final_text);
        auto playlist = AIPromptBuilder::parsePlaylistIndices(final_text, library_metadata.size(), &reasons_);
        if (!playlist.empty())
        {
            spdlog::info("Successfully generated playlist with {} tracks", playlist.size());
            return playlist;
        }

        spdlog::error("Could not extract playlist from final response:\n{}", final_text);
        reporter_.error("Could not parse playlist from response (full reply in ~/.cache/vibe-playlist/vibe-playlist.log)");
        return std::nullopt;
    }

    spdlog::error("Exceeded maximum turns in function calling loop");
    reporter_.error("ChatGPT exceeded maximum function calling turns");
    return std::nullopt;
}
