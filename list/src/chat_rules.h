/*
 * vibe-player
 * list/src/chat_rules.h
 *
 * What every playlist of a chat has to keep to: its length, variety and which tracks to
 * choose from. The user changes these with commands such as "/tracks 20".
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef CHAT_RULES_H
#define CHAT_RULES_H

#include "playlist_length.h"
#include "tag_filter.h"
#include "variety.h"

#include <string>
#include <vector>

struct ChatRules
{
    PlaylistLength length;
    VarietyRules variety;
    // As the user wrote them. A track has to match one of each, unless there are none.
    std::vector<std::string> genres;
    std::vector<std::string> artists;
    std::vector<std::string> years;

    // Whether there is a rule with this name: that of the option, without dashes
    static bool exists(const std::string &name);

    // Changes a rule. "off" removes it, and ";" separates several genres, artists or
    // years. Returns false, with the reason in problem, if the value makes no sense.
    bool set(const std::string &name, const std::string &value, std::string &problem);

    TagFilter filter() const;

    // Each rule in a few words, such as "20 tracks" and "genre: rock or jazz"
    std::vector<std::string> describe() const;
};

#endif // CHAT_RULES_H
