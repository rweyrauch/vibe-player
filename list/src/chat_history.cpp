/*
 * vibe-player
 * list/src/chat_history.cpp
 *
 * What was typed in the chat of vibe-playlist, kept for the next time as a shell does.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "chat_history.h"
#include "text_util.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <system_error>

#include <unistd.h>

#include <spdlog/spdlog.h>

namespace fs = std::filesystem;

void AddToHistory(std::vector<std::string> &lines, const std::string &line)
{
    constexpr size_t kMostLines = 100;
    if (line.find_first_not_of(' ') == std::string::npos || (!lines.empty() && lines.back() == line))
    {
        return;
    }
    lines.push_back(line);
    if (lines.size() > kMostLines)
    {
        lines.erase(lines.begin());
    }
}

std::string ChatHistoryPath()
{
    const char *home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.local/state/vibe-playlist/history";
}

std::vector<std::string> LoadChatHistory()
{
    std::vector<std::string> lines;
    std::ifstream in(ChatHistoryPath(), std::ios::binary);
    for (std::string line; std::getline(in, line);)
    {
        AddToHistory(lines, SafeText(line)); // Anything can have changed the file
    }
    return lines;
}

void SaveToChatHistory(const std::string &line)
{
    // Read it again, as another chat may have added to it
    std::vector<std::string> lines = LoadChatHistory();
    AddToHistory(lines, SafeText(line));

    // Write a new file and put it in place of the old one, which is then never left
    // half written
    const std::string path = ChatHistoryPath();
    const std::string temporary = path + "." + std::to_string(getpid());
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(temporary, std::ios::binary);
    // As private as a shell's history
    fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write, ec);
    for (const std::string &one : lines)
    {
        out << one << "\n";
    }
    out.close();
    if (out)
    {
        fs::rename(temporary, path, ec);
    }
    if (!out || ec)
    {
        spdlog::warn("Can't save the chat's history to {}", SafeText(path));
        fs::remove(temporary, ec);
    }
}
