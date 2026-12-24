/*
 * vibe-player
 * tests/unit/test_log_tail.cpp
 *
 * The end of the log that tui-player's log view shows.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "log_tail.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace
{
void Append(const std::string &path, const std::string &text)
{
    std::ofstream(path, std::ios::binary | std::ios::app) << text;
}

const std::string kPrefix = "[2026-12-23 18:12:56.733] [tui-player] ";
} // namespace

TEST(LogTail, FollowsTheFileAsItGrows)
{
    const TempDir dir;
    const std::string path = dir.file("a.log");
    LogTail log(path);
    EXPECT_FALSE(log.update()); // no file yet
    EXPECT_TRUE(log.lines().empty());

    Append(path, "one\n");
    EXPECT_TRUE(log.update());
    EXPECT_FALSE(log.update()); // nothing new
    Append(path, "two\nthr");
    EXPECT_TRUE(log.update());
    ASSERT_EQ(log.lines().size(), 3u);
    EXPECT_EQ(log.lines()[2].text, "thr");
    Append(path, "ee\n");
    EXPECT_TRUE(log.update());
    ASSERT_EQ(log.lines().size(), 3u);
    EXPECT_EQ(log.lines()[2].text, "three");

    std::filesystem::remove(path);
    EXPECT_TRUE(log.update());
    EXPECT_TRUE(log.lines().empty());
}

TEST(LogTail, KnowsTheLevelOfEachLine)
{
    const TempDir dir;
    const std::string path = dir.file("a.log");
    WriteFile(path, kPrefix + "[debug] a\n" + kPrefix + "[info] [error] b\n" + kPrefix + "[warning] c\n" +
                        kPrefix + "[error] d\nsecond line of d\n" + kPrefix + "[critical] e\n[odd\n");
    LogTail log(path);
    ASSERT_TRUE(log.update());
    std::vector<LogLevel> levels;
    for (const auto &line : log.lines())
        levels.push_back(line.level);
    EXPECT_EQ(levels, (std::vector<LogLevel>{LogLevel::Debug, LogLevel::Info, LogLevel::Warning, LogLevel::Error,
                                             LogLevel::Error, LogLevel::Error, LogLevel::Error}));
}

TEST(LogTail, ReadsOnlyTheEndOfALongFile)
{
    const TempDir dir;
    const std::string path = dir.file("a.log");
    std::string text;
    for (int i = 0; i < 50'000; ++i)
        text += "line " + std::to_string(i) + "\n";
    WriteFile(path, text);
    LogTail log(path);
    ASSERT_TRUE(log.update());
    EXPECT_LT(log.lines().size(), 10'000u);
    EXPECT_GT(log.lines().size(), 1'000u);
    EXPECT_EQ(log.lines().back().text, "line 49999");
    EXPECT_EQ(log.lines().front().text.substr(0, 5), "line "); // a whole line
}

TEST(LogTail, IsSafeToPrint)
{
    const TempDir dir;
    const std::string path = dir.file("a.log");
    WriteFile(path, "a\x1b[2Jb\xff\r\n");
    LogTail log(path);
    ASSERT_TRUE(log.update());
    EXPECT_EQ(log.lines()[0].text.find('\x1b'), std::string::npos);
    EXPECT_EQ(log.lines()[0].text.find('\xff'), std::string::npos);
}
