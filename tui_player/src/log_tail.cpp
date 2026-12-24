/*
 * vibe-player
 * tui_player/src/log_tail.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "log_tail.h"
#include "text_util.h"

#include <fstream>

namespace fs = std::filesystem;

namespace
{
    // How much of the end of the file to read: more than fits on a screen
    constexpr std::uintmax_t kTailBytes = 65'536;

    // spdlog writes "[date time] [name] [level] message". A line without a level
    // carries on the message above it.
    LogLevel LevelOf(const std::string &line, LogLevel previous)
    {
        if (line.empty() || line[0] != '[')
            return previous;
        const size_t name = line.find("] [");
        const size_t level = name == std::string::npos ? name : line.find("] [", name + 3);
        if (level == std::string::npos)
            return previous;
        const size_t start = level + 3;
        const std::string word = line.substr(start, line.find(']', start) - start);
        if (word == "error" || word == "critical")
            return LogLevel::Error;
        if (word == "warning")
            return LogLevel::Warning;
        if (word == "debug" || word == "trace")
            return LogLevel::Debug;
        return word == "info" ? LogLevel::Info : previous;
    }
} // namespace

bool LogTail::update()
{
    std::error_code size_error, time_error;
    std::uintmax_t size = fs::file_size(path_, size_error);
    fs::file_time_type modified = fs::last_write_time(path_, time_error);
    if (size_error || time_error)
    {
        size = 0;
        modified = {};
    }
    if (size == size_ && modified == modified_)
        return false;
    size_ = size;
    modified_ = modified;
    lines_.clear();

    std::ifstream in(path_, std::ios::binary);
    if (!in)
        return true;
    std::string line;
    if (size > kTailBytes)
    {
        // Start at a whole line
        in.seekg(static_cast<std::streamoff>(size - kTailBytes));
        std::getline(in, line);
    }
    LogLevel level = LogLevel::Info;
    while (std::getline(in, line))
    {
        level = LevelOf(line, level);
        lines_.push_back({SafeText(line), level});
    }
    return true;
}
