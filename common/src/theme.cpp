/*
 * vibe-player
 * common/src/theme.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "theme.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
constexpr Theme kDark = {
    .background = 0x101014,
    .popup = 0x1C1C24,
    .selection = 0x404040,
    .text = 0xD4C8A8,
    .strong = 0xF0F0E8,
    .muted = 0xA0A098,
    .faint = 0x6A6660,
    .track = 0x505048,
    .accent = 0x8FC8D8,
    .key = 0x5FD4D4,
    .violet = 0xB8A7DA,
    .progress = 0x7FC8A0,
    .playing = 0x98D8C8,
    .paused = 0xF4BF75,
    .stopped = 0xF09A8A,
};

constexpr Theme kLight = {
    .background = 0xFAFAF7,
    .popup = 0xECECE6,
    .selection = 0xD2DAE4,
    .text = 0x3A3A42,
    .strong = 0x101018,
    .muted = 0x66666E,
    .faint = 0x9A9AA0,
    .track = 0xC4C4C0,
    .accent = 0x1F6F9A,
    .key = 0x00706E,
    .violet = 0x6F4FA3,
    .progress = 0x2E7D4F,
    .playing = 0x1E7A5C,
    .paused = 0x8F5500,
    .stopped = 0xB3372B,
};

constexpr Theme kNord = {
    .background = 0x2E3440,
    .popup = 0x3B4252,
    .selection = 0x4C566A,
    .text = 0xD8DEE9,
    .strong = 0xECEFF4,
    .muted = 0xA3AEC2,
    .faint = 0x7685A3,
    .track = 0x4C566A,
    .accent = 0x81A1C1,
    .key = 0x88C0D0,
    .violet = 0xBE9BB8,
    .progress = 0xA3BE8C,
    .playing = 0x8FBCBB,
    .paused = 0xEBCB8B,
    .stopped = 0xE08D95,
};

constexpr Theme kGruvbox = {
    .background = 0x282828,
    .popup = 0x3C3836,
    .selection = 0x504945,
    .text = 0xEBDBB2,
    .strong = 0xFBF1C7,
    .muted = 0xA89984,
    .faint = 0x7C6F64,
    .track = 0x504945,
    .accent = 0x83A598,
    .key = 0x8EC07C,
    .violet = 0xD3869B,
    .progress = 0xB8BB26,
    .playing = 0xB8BB26,
    .paused = 0xFABD2F,
    .stopped = 0xFB4934,
};

// Some of the accents are darker than in the original, to be easier to read
constexpr Theme kSolarizedLight = {
    .background = 0xFDF6E3,
    .popup = 0xEEE8D5,
    .selection = 0xDDD6C1,
    .text = 0x586E75,
    .strong = 0x073642,
    .muted = 0x657B83,
    .faint = 0x93A1A1,
    .track = 0xCFC8B4,
    .accent = 0x2076B4,
    .key = 0x1F7F78,
    .violet = 0x6C71C4,
    .progress = 0x6A7A00,
    .playing = 0x6A7A00,
    .paused = 0x8F6C00,
    .stopped = 0xDC322F,
};

const std::vector<std::pair<std::string, Theme>> &Themes()
{
    static const std::vector<std::pair<std::string, Theme>> themes = {
        {"dark", kDark},       {"light", kLight},
        {"nord", kNord},       {"gruvbox", kGruvbox},
        {"solarized-light", kSolarizedLight},
    };
    return themes;
}

// The brightness of a color as people see it, from 0 to 1
double Luminance(Color color)
{
    const auto channel = [color](int shift)
    {
        const double value = ((color >> shift) & 0xFF) / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(16) + 0.7152 * channel(8) + 0.0722 * channel(0);
}

// From one color (0%) to another (100%)
Color Mix(Color from, Color to, int percent)
{
    const auto channel = [&](int shift)
    {
        const int a = static_cast<int>((from >> shift) & 0xFF);
        const int b = static_cast<int>((to >> shift) & 0xFF);
        return static_cast<Color>(a + (b - a) * percent / 100) << shift;
    };
    return channel(16) | channel(8) | channel(0);
}

// Text needs 4.5 to be easy to read; large text and symbols need 3. The colors
// people choose for a terminal are often in between.
constexpr double kReadable = 3.5;
} // namespace

double Contrast(Color a, Color b)
{
    const double x = Luminance(a), y = Luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

const std::vector<std::string> &BuiltInThemes()
{
    static const std::vector<std::string> names = []
    {
        std::vector<std::string> result;
        for (const auto &[name, theme] : Themes())
        {
            result.push_back(name);
        }
        return result;
    }();
    return names;
}

std::string ThemeChoices()
{
    std::string choices = kTerminalTheme;
    for (const std::string &name : BuiltInThemes())
    {
        choices += (name == BuiltInThemes().back() ? " or " : ", ") + name;
    }
    return choices;
}

std::optional<Theme> BuiltInTheme(const std::string &name)
{
    for (const auto &[known, theme] : Themes())
    {
        if (known == name)
        {
            return theme;
        }
    }
    return std::nullopt;
}

Theme ThemeFromTerminal(const TerminalColors &terminal)
{
    if (!terminal.background)
    {
        Theme theme = kDark;
        theme.background.reset();
        return theme;
    }
    const Color background = *terminal.background;
    const Color opposite = Contrast(background, 0xFFFFFF) >= Contrast(background, 0x000000) ? 0xFFFFFF : 0x000000;
    Color text = terminal.foreground.value_or(opposite);
    if (Contrast(text, background) < kReadable)
    {
        text = opposite;
    }

    Theme theme = opposite == 0xFFFFFF ? kDark : kLight;
    theme.background.reset();
    theme.popup = Mix(background, text, 8);
    theme.selection = Mix(background, text, 22);
    theme.text = text;
    theme.strong = text;

    // The first of the colors that can be read on the background and the
    // pop-ups, or else the first one moved as far towards the text as it takes
    const auto readable = [&](std::initializer_list<Color> colors)
    {
        const auto is_readable = [&](Color color)
        {
            return std::min(Contrast(color, background), Contrast(color, theme.popup)) >= kReadable;
        };
        for (const Color color : colors)
        {
            if (is_readable(color))
            {
                return color;
            }
        }
        for (int percent = 10; percent < 100; percent += 10)
        {
            const Color mixed = Mix(*colors.begin(), text, percent);
            if (is_readable(mixed))
            {
                return mixed;
            }
        }
        return text;
    };
    theme.muted = readable({Mix(background, text, 60)});
    theme.faint = Mix(background, text, 40);
    theme.track = Mix(background, text, 28);

    // The normal color, then the bright one; without a palette, the one of the
    // built-in theme
    const auto from_palette = [&](size_t index, Color built_in)
    {
        return terminal.palette ? readable({(*terminal.palette)[index], (*terminal.palette)[index + 8]})
                                : readable({built_in});
    };
    theme.stopped = from_palette(1, theme.stopped);
    theme.progress = from_palette(2, theme.progress);
    theme.playing = from_palette(2, theme.playing);
    theme.paused = from_palette(3, theme.paused);
    theme.accent = from_palette(4, theme.accent);
    theme.violet = from_palette(5, theme.violet);
    theme.key = from_palette(6, theme.key);
    return theme;
}
