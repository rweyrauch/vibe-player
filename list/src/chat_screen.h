/*
 * vibe-player
 * list/src/chat_screen.h
 *
 * The full-screen chat of vibe-playlist --tui, drawn with notcurses.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef CHAT_SCREEN_H
#define CHAT_SCREEN_H

#include "chat_session.h"
#include "theme.h"

#include <optional>

// Shows the session until the user leaves it or a signal ends it. Without a theme, it
// takes the terminal's own colors. Returns false if the terminal can't be used.
bool RunChatScreen(ChatSession &session, const std::optional<Theme> &theme);

#endif // CHAT_SCREEN_H
