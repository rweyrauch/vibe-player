/*
 * vibe-player
 * player/src/terminal.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "terminal.h"

#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include <string>

namespace
{
bool g_raw = false;
struct termios g_saved = {};

// Bytes read from stdin that ReadKey has not returned yet. Reading goes
// straight to the file descriptor, not through stdio, so nothing waits unseen
// in a stdio buffer.
std::string g_pending;

// Appends whatever stdin has ready to g_pending, without blocking
void ReadAvailable()
{
    for (;;)
    {
        struct pollfd pfd = {STDIN_FILENO, POLLIN, 0};
        if (poll(&pfd, 1, 0) <= 0 || !(pfd.revents & POLLIN))
            return;
        char buf[64];
        const ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
        if (n <= 0)
            return;
        g_pending.append(buf, static_cast<size_t>(n));
    }
}
} // namespace

void SetRawMode(bool on)
{
    if (on && !g_raw)
    {
        if (tcgetattr(STDIN_FILENO, &g_saved) != 0)
            return; // not a terminal
        struct termios raw = g_saved;
        raw.c_lflag &= ~(ICANON | ECHO);
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0)
            g_raw = true;
    }
    else if (!on && g_raw)
    {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_saved);
        g_raw = false;
    }
}

int TerminalColumns()
{
    struct winsize size = {};
    return ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 ? size.ws_col : 0;
}

int ReadKey()
{
    ReadAvailable();
    if (g_pending.empty())
        return kNoKey;

    const unsigned char first = static_cast<unsigned char>(g_pending[0]);
    if (first != kKeyEscape)
    {
        g_pending.erase(0, 1);
        return first;
    }

    // Escape on its own, or followed by a key that doesn't start a sequence
    // (Alt+key): return Escape and leave the next key for the next call
    if (g_pending.size() == 1 || (g_pending[1] != '[' && g_pending[1] != 'O'))
    {
        g_pending.erase(0, 1);
        return kKeyEscape;
    }

    // ESC [ or ESC O, then parameter bytes, then a final byte in 0x40-0x7E
    size_t end = 2;
    while (end < g_pending.size() &&
           (static_cast<unsigned char>(g_pending[end]) < 0x40 ||
            static_cast<unsigned char>(g_pending[end]) > 0x7E))
    {
        ++end;
    }
    if (end >= g_pending.size())
    {
        // An incomplete sequence: terminals send each one in a single write, so
        // drop it rather than wait for bytes that may never come
        g_pending.clear();
        return kNoKey;
    }

    const char final_byte = g_pending[end];
    g_pending.erase(0, end + 1);
    switch (final_byte)
    {
    case 'A':
        return kKeyUp;
    case 'B':
        return kKeyDown;
    case 'C':
        return kKeyRight;
    case 'D':
        return kKeyLeft;
    default:
        return kNoKey;
    }
}
