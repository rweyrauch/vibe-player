/*
 * vibe-player
 * list/src/run_player.h
 *
 * Opens a playlist in tui-player, for the chat.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef RUN_PLAYER_H
#define RUN_PLAYER_H

#include <csignal>
#include <string>

// Runs tui-player on this terminal until the user leaves it. Takes the one beside this
// program, or else the one on the PATH. Ends it if stop is set by a signal. Returns what
// went wrong, safe to print; empty if nothing did.
std::string RunPlayer(const std::string &playlist_file, const volatile sig_atomic_t &stop);

#endif // RUN_PLAYER_H
