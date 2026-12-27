/*
 * vibe-player
 * list/src/ai_backend_claude.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_claude.h"
#include "ai_prompt_builder.h"
#include "http_post.h"
#include "library_search.h"
#include "library_tools.h"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <thread>
#include <chrono>
#include <algorithm>
#include <sstream>
#include <utility>

using json = nlohmann::json;

ClaudeBackend::ClaudeBackend(std::string api_key, ClaudeModel model)
    : api_key_(std::move(api_key)), model_(getModelId(model))
{
}

ClaudeBackend::ClaudeBackend(std::string api_key, std::string model_id)
    : api_key_(std::move(api_key)), model_(std::move(model_id))
{
}

std::string ClaudeBackend::getModelId(ClaudeModel model)
{
    switch (model)
    {
    case ClaudeModel::FAST:
        return "claude-haiku-5-5";
    case ClaudeModel::BALANCED:
        return "claude-sonnet-5-5";
    case ClaudeModel::BEST:
        return "claude-opus-5-5";
    default:
        return "claude-haiku-5-5";
    }
}

ClaudeModel ClaudeBackend::parseModelPreset(const std::string &preset)
{
    std::string lower = preset;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

    if (lower == "fast" || lower == "haiku")
    {
        return ClaudeModel::FAST;
    }
    else if (lower == "balanced" || lower == "sonnet")
    {
        return ClaudeModel::BALANCED;
    }
    else if (lower == "best" || lower == "opus")
    {
        return ClaudeModel::BEST;
    }

    // Default to fast
    return ClaudeModel::FAST;
}

bool ClaudeBackend::validate(std::string &error_message) const
{
    if (api_key_.empty())
    {
        error_message = "ANTHROPIC_API_KEY not set. Get a key from https://console.anthropic.com";
        return false;
    }
    return true;
}

json ClaudeBackend::buildToolDefinitions() const
{
    // Shared specs are already in the Messages API shape: {name, description, input_schema}
    return LibraryTools::toolSpecs();
}

std::optional<std::vector<std::string>> ClaudeBackend::generate(
    const std::string& user_prompt,
    const std::vector<TrackMetadata>& library_metadata,
    StreamCallback /*stream_callback*/,
    bool /*verbose*/,
    const TrackMetadata* like) {
    UsageMeter meter(model_);
    auto playlist = runToolLoop(user_prompt, library_metadata, like, meter);
    spending_.add(meter);
    meter.report(reporter_); // Also after an error: the requests before it still cost something
    return playlist;
}

std::optional<std::vector<std::string>> ClaudeBackend::runToolLoop(
    const std::string& user_prompt,
    const std::vector<TrackMetadata>& library_metadata,
    const TrackMetadata* like,
    UsageMeter& meter) {

    if (library_metadata.empty()) {
        reporter_.error("No tracks in library");
        return std::nullopt;
    }

    spdlog::info("Claude Backend: Generating playlist for prompt: '{}'", user_prompt);
    spdlog::info("Using tool-enabled search across {} tracks", library_metadata.size());

    // Create library search engine for the full library
    LibrarySearch search_engine(library_metadata);

    // Create HTTPS client
    const NoBrokenPipeSignal no_signal;
    httplib::SSLClient client(API_ENDPOINT);
    client.set_connection_timeout(30, 0);
    client.set_read_timeout(300, 0);  // Longer timeout for tool use + thinking

    // Set headers
    httplib::Headers headers = {
        {"x-api-key", api_key_},
        {"anthropic-version", API_VERSION},
        {"content-type", "application/json"}
    };

    // Initialize conversation
    json::array_t messages;
    messages.push_back({
        {"role", "user"},
        {"content", current_.empty()
            ? AIPromptBuilder::toolSearchUserMessage(user_prompt, library_metadata.size(), like, track_count_, variety_)
            : AIPromptBuilder::toolSearchRefineMessage(user_prompt, library_metadata, current_, pinned_, track_count_, variety_)}
    });

    // Built once: the system prompt and tools stay identical on every turn
    const std::string system_prompt = AIPromptBuilder::toolSearchInstructions(shouldGiveReasons());
    const json tools = buildToolDefinitions();

    spdlog::debug("Generating AI playlist using tool search...");

    // Tool use loop
    const int MAX_TURNS = 10;
    for (int turn = 0; turn < MAX_TURNS; turn++) {
        spdlog::debug("Tool use turn {}/{}", turn + 1, MAX_TURNS);

        // Build request with tools
        json request_body = {
            {"model", model_},
            {"max_tokens", 16000},  // Thinking tokens count against this limit
            {"system", system_prompt},
            {"messages", messages},
            {"tools", tools},
            // Constrains the final text reply to {"tracks": [...]}; tool calls are unaffected
            {"output_config", {{"format", {
                {"type", "json_schema"},
                {"schema", AIPromptBuilder::playlistSchema(shouldGiveReasons())}
            }}}}
        };

        spdlog::debug("Sending request to Claude API");
        auto response = PostJson(client, "/v1/messages", headers, request_body.dump(), stop_);
        if (stop_.stop_requested()) {
            return std::nullopt;
        }

        if (!response || response->status != 200) {
            if (response) {
                spdlog::error("Claude API returned status {}", response->status);
                reporter_.error("Claude API returned status " + std::to_string(response->status));
                if (response->status >= 400) {
                    spdlog::error("Error response: {}", response->body);
                    const std::string reason = AIPromptBuilder::describeApiError(response->body);
                    if (!reason.empty())
                        reporter_.error(reason);
                }
            } else {
                spdlog::error("Failed to connect to Claude API");
                reporter_.error("Failed to connect to Claude API");
            }
            return std::nullopt;
        }

        // Parse response
        json response_json;
        try {
            response_json = json::parse(response->body);
        } catch (const std::exception& e) {
            spdlog::error("Failed to parse API response: {}", e.what());
            reporter_.error(std::string("Failed to parse API response: ") + e.what());
            return std::nullopt;
        }

        spdlog::debug("Response: {}", response_json.dump(2));
        meter.add(ClaudeUsage(response_json));

        // Check stop reason
        std::string stop_reason = response_json.value("stop_reason", "");

        // Add assistant's response to conversation
        if (response_json.contains("content")) {
            messages.push_back({
                {"role", "assistant"},
                {"content", response_json["content"]}
            });
        }

        // Handle tool use
        if (stop_reason == "tool_use") {
            spdlog::info("Claude is using tools to search the library...");

            // Process all tool use requests
            json::array_t tool_results;
            for (const auto& content_block : response_json["content"]) {
                if (content_block.value("type", "") == "tool_use") {
                    // operator[] on a const json is undefined for a missing key
                    const std::string tool_name = content_block.value("name", "");
                    const std::string tool_use_id = content_block.value("id", "");
                    const json tool_input = content_block.value("input", json::object());

                    spdlog::info("Executing tool: {}", tool_name);

                    // Execute the tool
                    json result = LibraryTools::execute(tool_name, tool_input, search_engine);

                    tool_results.push_back({
                        {"type", "tool_result"},
                        {"tool_use_id", tool_use_id},
                        {"content", result.dump()}
                    });
                }
            }

            // Add tool results to conversation
            messages.push_back({
                {"role", "user"},
                {"content", tool_results}
            });

            continue;  // Continue the loop

        } else if (stop_reason == "end_turn") {
            // Extract final answer
            std::string text_content;
            for (const auto& content_block : response_json["content"]) {
                if (content_block.value("type", "") == "text") {
                    text_content += content_block.value("text", "");
                }
            }
            spdlog::debug("Final response text: {}", text_content);

            auto playlist = AIPromptBuilder::parsePlaylistIndices(text_content, library_metadata.size(), &reasons_);
            if (!playlist.empty()) {
                spdlog::info("Successfully generated playlist with {} tracks", playlist.size());
                return playlist;
            }

            spdlog::error("Could not extract playlist from final response:\n{}", text_content);
            reporter_.error("Could not parse playlist from response (full reply in ~/.cache/vibe-playlist/vibe-playlist.log)");
            return std::nullopt;

        } else if (stop_reason == "max_tokens") {
            spdlog::error("Claude response hit the max_tokens limit");
            reporter_.error("Claude's response was cut off (max_tokens reached)");
            return std::nullopt;

        } else if (stop_reason == "refusal") {
            spdlog::error("Claude declined the request (stop_reason: refusal)");
            reporter_.error("Claude declined to generate this playlist");
            return std::nullopt;

        } else {
            spdlog::error("Unexpected stop_reason: {}", stop_reason);
            reporter_.error("Unexpected API response");
            return std::nullopt;
        }
    }

    spdlog::error("Exceeded maximum tool use turns");
    reporter_.error("Tool search took too many turns");
    return std::nullopt;
}
