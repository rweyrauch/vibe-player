/*
 * vibe-player
 * tests/unit/test_theme.cpp
 *
 * tui-player's built-in themes, and the one made from the terminal's colors.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "theme.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace
{
// The colors text is written in
std::vector<Color> TextColors(const Theme &theme)
{
    return {theme.text,   theme.strong,   theme.muted,   theme.accent, theme.key,
            theme.violet, theme.progress, theme.playing, theme.paused, theme.stopped};
}

void ExpectReadable(const Theme &theme, Color background)
{
    for (const Color color : TextColors(theme))
    {
        EXPECT_GE(Contrast(color, background), 3.0) << std::hex << color << " on " << background;
        EXPECT_GE(Contrast(color, theme.popup), 3.0) << std::hex << color << " on pop-up " << theme.popup;
    }
    EXPECT_GE(Contrast(theme.strong, theme.selection), 3.0);
}

constexpr std::array<Color, 16> kUbuntuPalette = {
    0x171421, 0xC01C28, 0x26A269, 0xA2734C, 0x12488B, 0xA347BA, 0x2AA1B3, 0xD0CFCC,
    0x5E5C64, 0xF66151, 0x33D17A, 0xE9AD0C, 0x2A7BDE, 0xC061CB, 0x33C7DE, 0xFFFFFF};
} // namespace

TEST(Theme, ContrastGoesFromOneToTwentyOne)
{
    EXPECT_NEAR(Contrast(0x000000, 0xFFFFFF), 21.0, 0.01);
    EXPECT_NEAR(Contrast(0x123456, 0x123456), 1.0, 0.01);
    EXPECT_NEAR(Contrast(0x777777, 0xFFFFFF), 4.48, 0.01);
}

TEST(Theme, BuiltInThemesAreReadable)
{
    EXPECT_GE(BuiltInThemes().size(), 3u);
    for (const std::string &name : BuiltInThemes())
    {
        SCOPED_TRACE(name);
        const auto theme = BuiltInTheme(name);
        ASSERT_TRUE(theme);
        ASSERT_TRUE(theme->background);
        ExpectReadable(*theme, *theme->background);
    }
    EXPECT_FALSE(BuiltInTheme("terminal"));
    EXPECT_FALSE(BuiltInTheme(""));
}

TEST(Theme, UsesTheColorsOfTheTerminal)
{
    const Theme theme = ThemeFromTerminal({0xD0CFCC, 0x171421, kUbuntuPalette});
    EXPECT_FALSE(theme.background); // the terminal's own shows
    EXPECT_EQ(theme.text, 0xD0CFCCu);
    EXPECT_EQ(theme.progress, 0x26A269u);
    EXPECT_EQ(theme.key, 0x2AA1B3u);
    // Both blues are too dark for the background; the bright one is close enough
    EXPECT_EQ(theme.accent, 0x2A7BDEu);
    ExpectReadable(theme, 0x171421);
}

TEST(Theme, StaysReadableOnAnyTerminal)
{
    for (const Color background : {0x000000u, 0x282828u, 0x300A24u, 0x777777u, 0x808080u, 0xFDF6E3u, 0xFFFFFFu})
    {
        SCOPED_TRACE(background);
        ExpectReadable(ThemeFromTerminal({std::nullopt, background, kUbuntuPalette}), background);
        ExpectReadable(ThemeFromTerminal({std::nullopt, background, std::nullopt}), background);
        // Text in the color of the background can't be right
        ExpectReadable(ThemeFromTerminal({background, background, std::nullopt}), background);
    }
}

TEST(Theme, IsDarkWhenTheTerminalDoesNotSay)
{
    const Theme theme = ThemeFromTerminal({0x202020, std::nullopt, kUbuntuPalette});
    EXPECT_FALSE(theme.background);
    EXPECT_EQ(theme.text, BuiltInTheme("dark")->text);
}
