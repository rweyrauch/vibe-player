/*
 * vibe-player
 * common/include/terminal_ui.h
 *
 * What the full-screen programs share: reading keys, the mouse and the
 * terminal's colors through notcurses.
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TERMINAL_UI_H
#define TERMINAL_UI_H

#include "theme.h"

#include <string>

struct notcurses;

// A key or mouse button that was pressed
struct KeyPress
{
    char32_t id = 0; // the character, or one of notcurses' NCKEY_ values
    // For the mouse, the place on the screen
    int row = 0;
    int column = 0;
    std::string text; // what the key types, if anything
    bool ctrl = false; // whether Ctrl was held
};

// Waits for the next key or mouse button; its id is 0 if none was pressed in time
KeyPress WaitForKey(struct notcurses *context, int timeout_ms);

// The next one that is already there; its id is 0 if there is none
KeyPress NextKey(struct notcurses *context);

// The colors the terminal uses, as far as it told notcurses
TerminalColors ReadTerminalColors(struct notcurses *context);

#endif // TERMINAL_UI_H
