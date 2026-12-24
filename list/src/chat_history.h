/*
 * vibe-player
 * list/src/chat_history.h
 *
 * What was typed in the chat of vibe-playlist, kept for the next time as a shell does.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef CHAT_HISTORY_H
#define CHAT_HISTORY_H

#include <string>
#include <vector>

// Adds a line, and leaves out the oldest if there are more than 100. A blank line, or the
// same one again, isn't added.
void AddToHistory(std::vector<std::string> &lines, const std::string &line);

// ~/.local/state/vibe-playlist/history
std::string ChatHistoryPath();

// The saved lines, the oldest first; none if there is no file
std::vector<std::string> LoadChatHistory();

// Adds a line to the file. Problems are only logged, as the chat works without it.
void SaveToChatHistory(const std::string &line);

#endif // CHAT_HISTORY_H
