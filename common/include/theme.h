/*
 * vibe-player
 * common/include/theme.h
 *
 * The colors of the full-screen programs: a few built-in themes, and one made from the colors
 * the terminal itself uses.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef THEME_H
#define THEME_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using Color = std::uint32_t; // 0xRRGGBB

struct Theme
{
    // Painted on the whole screen; without one, the terminal's own shows
    std::optional<Color> background;
    Color popup = 0;     // background of the pop-ups and the lyrics panel
    Color selection = 0; // background of the selected track

    Color text = 0;
    Color strong = 0; // the song title, headings and the current line of the lyrics
    Color muted = 0;  // hints and what is unknown
    Color faint = 0;  // lyrics far from the current line
    Color track = 0;  // the rest of the progress bar, and the scroll bar

    Color accent = 0;   // the program's title and borders
    Color key = 0;      // keys, labels and the artist
    Color violet = 0;   // the album, volume and border of the lyrics
    Color progress = 0; // the progress bar and time, and border of the playlist
    Color playing = 0;
    Color paused = 0;  // and warnings
    Color stopped = 0; // and errors
};

// What a terminal says about its colors; empty where it doesn't
struct TerminalColors
{
    std::optional<Color> foreground;
    std::optional<Color> background;
    // Black, red, green, yellow, blue, magenta, cyan and white, then the same in bright
    std::optional<std::array<Color, 16>> palette;
};

// The name of the theme that ThemeFromTerminal makes
inline constexpr const char *kTerminalTheme = "terminal";

// The names of the built-in themes, which paint their own background
const std::vector<std::string> &BuiltInThemes();
// All that can be chosen, for messages: "terminal, dark, light, ... or solarized-light"
std::string ThemeChoices();
// nullopt if there is none with this name
std::optional<Theme> BuiltInTheme(const std::string &name);

// Uses the terminal's own colors and leaves its background alone. Colors that
// would be hard to read on that background are adjusted. If the terminal doesn't
// say what its background is, it is taken to be dark.
Theme ThemeFromTerminal(const TerminalColors &terminal);

// How well two colors can be told apart, from 1 to 21, as defined by WCAG
double Contrast(Color a, Color b);

#endif // THEME_H
