/*
 * vibe-player
 * tui_player/src/log_tail.h
 *
 * The end of a log file that is still being written, for tui-player's log view.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef LOG_TAIL_H
#define LOG_TAIL_H

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

enum class LogLevel
{
    Debug,
    Info,
    Warning,
    Error
};

struct LogLine
{
    std::string text; // safe to show on a terminal
    LogLevel level = LogLevel::Info;
};

class LogTail
{
public:
    explicit LogTail(std::filesystem::path path) : path_(std::move(path)) {}

    // Reads the end of the file again if it has changed. Returns whether it had.
    // A missing file counts as empty.
    bool update();

    // The last lines of the file, oldest first
    const std::vector<LogLine> &lines() const { return lines_; }

    const std::filesystem::path &path() const { return path_; }

private:
    std::filesystem::path path_;
    std::uintmax_t size_ = 0;
    std::filesystem::file_time_type modified_;
    std::vector<LogLine> lines_;
};

#endif // LOG_TAIL_H
