/*
 * vibe-player
 * tests/unit/test_chat_history.cpp
 *
 * What was typed in the chat of vibe-playlist, and its file.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "chat_history.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

using Strings = std::vector<std::string>;

TEST(ChatHistory, KeepsTheLastHundredLines)
{
    Strings lines;
    for (int i = 1; i <= 105; ++i)
        AddToHistory(lines, std::to_string(i));
    AddToHistory(lines, "105");
    AddToHistory(lines, "  ");
    AddToHistory(lines, "");
    ASSERT_EQ(lines.size(), 100u);
    EXPECT_EQ(lines.front(), "6");
    EXPECT_EQ(lines.back(), "105");
}

TEST(ChatHistory, IsKeptInAFile)
{
    const TempDir dir;
    const ScopedEnv home("HOME", dir.path().string());
    EXPECT_EQ(LoadChatHistory(), Strings());
    SaveToChatHistory("slower");
    SaveToChatHistory("caf\u00e9\nmusic"); // Each has to stay on one line
    SaveToChatHistory("/play");
    EXPECT_EQ(LoadChatHistory(), (Strings{"slower", "caf\u00e9 music", "/play"}));
    using std::filesystem::perms;
    EXPECT_EQ(std::filesystem::status(ChatHistoryPath()).permissions(), perms::owner_read | perms::owner_write);

    // Edited by hand, damaged, or too long
    std::string text = "gone\n";
    for (int i = 0; i < 99; ++i)
        text += std::to_string(i) + "\n";
    WriteFile(ChatHistoryPath(), text + "\n\x1b[31mred\xff");
    const Strings lines = LoadChatHistory();
    ASSERT_EQ(lines.size(), 100u);
    EXPECT_EQ(lines.front(), "0");
    EXPECT_EQ(lines.back(), "[31mred");
}

TEST(ChatHistory, DoesWithoutAFile)
{
    const TempDir dir;
    const ScopedEnv home("HOME", dir.file("home"));
    WriteFile(dir.file("home"), "a file instead of a folder");
    SaveToChatHistory("slower");
    EXPECT_EQ(LoadChatHistory(), Strings());
}
