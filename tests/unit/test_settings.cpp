/*
 * vibe-player
 * tests/unit/test_settings.cpp
 *
 * Reading the players' settings file.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "settings.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <sstream>

namespace
{
std::optional<Settings> Parse(const std::string &text, std::string &error)
{
    std::istringstream in(text);
    return Settings::parse(in, error);
}
} // namespace

TEST(Settings, ReadsNamesAndValues)
{
    std::string error;
    const auto settings = Parse("# My settings\n\n  Volume=40\r\ntheme = Nord  # like my editor\nrepeat = off\nrepeat = all",
                                error);
    ASSERT_TRUE(settings) << error;
    EXPECT_EQ(settings->choose("volume", std::nullopt, "25").value, "40");
    EXPECT_EQ(settings->choose("theme", std::nullopt, "terminal").value, "Nord");
    EXPECT_EQ(settings->choose("repeat", std::nullopt, "off").value, "all"); // the last one counts
}

TEST(Settings, TheCommandLineGoesFirst)
{
    const ScopedEnv home("HOME", "/home/me");
    std::string error;
    const auto settings = Parse("volume = 40\n", error);
    ASSERT_TRUE(settings);
    const OptionValue given = settings->choose("volume", "70", "25");
    EXPECT_EQ(given.value, "70");
    EXPECT_EQ(given.source, "--volume");
    const OptionValue in_file = settings->choose("volume", std::nullopt, "25");
    EXPECT_EQ(in_file.source, "volume in /home/me/.config/vibe-player/settings.conf");
    EXPECT_EQ(settings->choose("theme", std::nullopt, "terminal").value, "terminal");
}

TEST(Settings, SaysWhereAMistakeIs)
{
    std::string error;
    EXPECT_FALSE(Parse("volume = 40\n\nvolum = 50\n", error));
    EXPECT_EQ(error, "line 3: there is no setting 'volum', only volume, even-volume, repeat, lyrics, lyrics-layout, spectrum, blitter, theme, library and ai-backend");
    for (const char *line : {"volume", "volume =", "= 40", "[players]", "volume 40"})
    {
        EXPECT_FALSE(Parse(line, error)) << line;
        EXPECT_NE(error.find("is not a setting"), std::string::npos) << error;
    }
}

TEST(Settings, LoadsTheFileIfThereIsOne)
{
    const TempDir dir;
    const ScopedEnv home("HOME", dir.path().string());
    std::string error;
    auto settings = Settings::load(error);
    ASSERT_TRUE(settings) << error;
    EXPECT_EQ(settings->choose("volume", std::nullopt, "25").value, "25");

    WriteFile(SettingsPath(), "volume = 40\n");
    settings = Settings::load(error);
    ASSERT_TRUE(settings) << error;
    EXPECT_EQ(settings->choose("volume", std::nullopt, "25").value, "40");

    std::filesystem::remove(SettingsPath());
    std::filesystem::create_directory(SettingsPath());
    EXPECT_FALSE(Settings::load(error));
    EXPECT_EQ(error, SettingsPath() + ": it can't be read");
}

TEST(Settings, ParsesValues)
{
    EXPECT_FLOAT_EQ(ParseVolume("40").value_or(-1), 0.4f);
    EXPECT_FLOAT_EQ(ParseVolume("100%").value_or(-1), 1.0f);
    EXPECT_FLOAT_EQ(ParseVolume("0").value_or(-1), 0.0f);
    for (const char *bad : {"", "%", "101", "-1", "0.5", "loud", "40 %", "4O", "99999999999"})
    {
        EXPECT_FALSE(ParseVolume(bad)) << bad;
    }
    EXPECT_EQ(ParseRepeat("One"), RepeatMode::One);
    EXPECT_EQ(ParseRepeat("all"), RepeatMode::All);
    EXPECT_EQ(ParseRepeat("off"), RepeatMode::Off);
    EXPECT_FALSE(ParseRepeat("yes"));
    EXPECT_EQ(ParseSwitch("Yes"), true);
    EXPECT_EQ(ParseSwitch("off"), false);
    EXPECT_FALSE(ParseSwitch("maybe"));
}

TEST(Settings, ExpandsTheHomeFolder)
{
    const ScopedEnv home("HOME", "/home/me");
    EXPECT_EQ(ExpandHome("~/Music"), "/home/me/Music");
    EXPECT_EQ(ExpandHome("~"), "/home/me");
    EXPECT_EQ(ExpandHome("~you/Music"), "~you/Music");
    EXPECT_EQ(ExpandHome("/a/~/b"), "/a/~/b");
}
