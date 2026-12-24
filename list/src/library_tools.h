/*
 * vibe-player
 * list/src/library_tools.h
 *
 * Library search tools shared by the tool-using AI backends (Claude, ChatGPT).
 * Definitions are provider-neutral; each backend wraps them in its API's format.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef LIBRARY_TOOLS_H
#define LIBRARY_TOOLS_H

#include "library_search.h"
#include "metadata.h"
#include <cstddef>
#include <nlohmann/json.hpp>
#include <string>

namespace LibraryTools
{
    // Returns an array of {"name", "description", "input_schema"} objects,
    // where input_schema is a JSON Schema for the tool's arguments.
    nlohmann::json toolSpecs();

    // A track as the search results show it: its library index and its tags
    nlohmann::json trackJson(size_t index, const TrackMetadata &track);

    // Runs a tool and returns its JSON result. Invalid arguments or an unknown
    // tool name produce {"error": "..."} instead of throwing.
    nlohmann::json execute(const std::string &tool_name,
                           const nlohmann::json &input,
                           const LibrarySearch &search);
}

#endif // LIBRARY_TOOLS_H
