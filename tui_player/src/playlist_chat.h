/*
 * vibe-player
 * tui_player/src/playlist_chat.h
 *
 * Changes the playlist in the chat of vibe-playlist, which runs as a program of its own.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYLIST_CHAT_H
#define PLAYLIST_CHAT_H

#include <functional>
#include <optional>
#include <string>

#include "playlist.h"

struct PlaylistChatResult
{
    std::string problem;              // Safe to print; empty if nothing went wrong
    std::optional<Playlist> playlist; // To play from now on, with its tags; nothing for no change
    std::string saved_as;             // The file it is in; empty if the user hasn't saved it
};

// Opens the chat on this terminal, which must not be in use, and returns when the user
// leaves it. save_as is the file to suggest for saving, and may be empty. See RunProgram
// for poll.
PlaylistChatResult RunPlaylistChat(const Playlist &playlist, const std::string &save_as, const std::string &theme,
                                   const std::function<bool()> &poll);

#endif // PLAYLIST_CHAT_H
