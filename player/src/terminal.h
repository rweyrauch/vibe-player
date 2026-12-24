/*
 * vibe-player
 * player/src/terminal.h
 *
 * The little terminal handling vibe-player needs: ANSI colors for the status
 * line, and reading single keys without waiting for Enter.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TERMINAL_H
#define TERMINAL_H

// ANSI color and style sequences
namespace ansi
{
inline constexpr char Reset[] = "\033[0m";
inline constexpr char Green[] = "\033[32m";
inline constexpr char Yellow[] = "\033[33m";
inline constexpr char Magenta[] = "\033[35m";
inline constexpr char Cyan[] = "\033[36m";
inline constexpr char BoldRed[] = "\033[1;31m";
inline constexpr char BoldGreen[] = "\033[1;32m";
inline constexpr char BoldYellow[] = "\033[1;33m";
inline constexpr char BoldCyan[] = "\033[1;36m";
inline constexpr char BoldWhite[] = "\033[1;37m";
inline constexpr char ClearToEnd[] = "\033[K"; // from the cursor to the end of the line
} // namespace ansi

// What ReadKey returns besides a byte value (0-255)
enum Key : int
{
    kNoKey = -1,
    kKeyEscape = 27,
    kKeyUp = 256,
    kKeyDown,
    kKeyRight,
    kKeyLeft,
};

// Turns line buffering and echo off for the terminal on stdin (on = true),
// or restores the settings it had before (on = false). Does nothing if stdin
// is not a terminal.
void SetRawMode(bool on);

// The width in columns of the terminal on stdout, or 0 if it isn't a terminal
// or the width isn't known.
int TerminalColumns();

// Returns the next key pressed without waiting: a byte, one of the arrow keys,
// or kNoKey if nothing has been typed. Other escape sequences (function keys,
// Home, End and so on) are read and ignored. Needs SetRawMode(true).
int ReadKey();

#endif // TERMINAL_H
