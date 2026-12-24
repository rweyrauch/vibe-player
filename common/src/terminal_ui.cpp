/*
 * vibe-player
 * common/src/terminal_ui.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "terminal_ui.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <thread>

#include <notcurses/notcurses.h>

namespace
{
// The text a key types, which depends on Shift and the keyboard's layout; empty
// for shortcuts and keys such as the arrows
std::string TypedText(const ncinput &input)
{
    if (input.modifiers & (NCKEY_MOD_ALT | NCKEY_MOD_CTRL | NCKEY_MOD_SUPER | NCKEY_MOD_HYPER | NCKEY_MOD_META))
    {
        return "";
    }
    std::string text;
    for (const uint32_t character : input.eff_text)
    {
        if (character == 0)
        {
            break;
        }
        // Not the arrows and the like, nor keys the terminal numbers in the
        // private use area
        unsigned char utf8[8] = {};
        const bool is_private = character >= 0xE000 && character <= 0xF8FF;
        if (character <= 0x10FFFF && !is_private && notcurses_ucs32_to_utf8(&character, 1, utf8, sizeof(utf8)) > 0)
        {
            text += reinterpret_cast<const char *>(utf8);
        }
    }
    const bool is_control = text.size() == 1 && (static_cast<unsigned char>(text[0]) < 0x20 || text[0] == 0x7F);
    return is_control ? "" : text;
}

// Returns the next key or mouse button pressed, waiting until deadline (on
// CLOCK_MONOTONIC; null for no wait); its id is 0 if there is none. Terminals with the kitty keyboard
// protocol also report keys being released, which must not count as another
// press.
KeyPress ReadKeyPress(struct notcurses *context, const struct timespec *deadline)
{
    const struct timespec no_wait = {0, 0};
    for (;;)
    {
        ncinput ni = {};
        const char32_t ch = notcurses_get(context, deadline ? deadline : &no_wait, &ni);
        if (ch == static_cast<char32_t>(-1) || ch == NCKEY_EOF)
        {
            // Input failed or ended, and will report that again at once every
            // time: don't spin
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            return {};
        }
        if (ch == 0 || ni.evtype != NCTYPE_RELEASE)
        {
            return {ch, ni.y, ni.x, TypedText(ni), ncinput_ctrl_p(&ni)};
        }
    }
}
} // namespace

KeyPress WaitForKey(struct notcurses *context, int timeout_ms)
{
    // notcurses_get takes the time to give up at, not how long to wait
    struct timespec deadline = {};
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_nsec += timeout_ms * 1000000L;
    deadline.tv_sec += deadline.tv_nsec / 1000000000L;
    deadline.tv_nsec %= 1000000000L;
    return ReadKeyPress(context, &deadline);
}

KeyPress NextKey(struct notcurses *context)
{
    return ReadKeyPress(context, nullptr);
}

TerminalColors ReadTerminalColors(struct notcurses *context)
{
    TerminalColors colors;
    uint32_t color = 0;
    if (notcurses_default_foreground(context, &color) == 0)
    {
        colors.foreground = color;
    }
    if (notcurses_default_background(context, &color) == 0)
    {
        colors.background = color;
    }
    if (ncpalette *palette = ncpalette_new(context))
    {
        std::array<Color, 16> basic = {};
        for (size_t i = 0; i < basic.size(); ++i)
        {
            ncpalette_get(palette, static_cast<int>(i), &basic[i]);
        }
        ncpalette_free(palette);
        // All black if the terminal didn't say
        if (std::any_of(basic.begin(), basic.end(), [](Color c) { return c != 0; }))
        {
            colors.palette = basic;
        }
    }
    return colors;
}
