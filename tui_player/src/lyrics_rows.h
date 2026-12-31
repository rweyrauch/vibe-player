/*
 * vibe-player
 * tui_player/src/lyrics_rows.h
 *
 * Which lyrics to show on which rows of the screen, and how much of them has been sung.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TUI_PLAYER_LYRICS_ROWS_H
#define TUI_PLAYER_LYRICS_ROWS_H

#include "lyrics.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// What the lyrics view is showing, so it is only redrawn when this changes
struct LyricsPlace
{
    // The current line of synced lyrics, or -1 before the first. Unsynced lyrics
    // scroll with the song's progress: how many rows have scrolled off the top.
    int line = 0;
    int word = -1; // The current word of that line, if its words have times
    bool operator==(const LyricsPlace &) const = default;
};

// The place at position_ms, in a view of content_rows rows of width columns.
// Unsynced lyrics reach the last row as the song ends.
LyricsPlace FindLyricsPlace(const Lyrics &lyrics, int64_t position_ms, int64_t duration_ms,
                            int content_rows, int width);

// One row of lyric text to draw
struct LyricRow
{
    int row = 0;
    std::string text;
    int distance = 0;     // Lines away from the current one, to fade it; 0 in unsynced lyrics
    std::size_t sung = 0; // Bytes at the start of text up to and including the current word
};

// The rows visible in content_rows rows starting at first_row, with each lyric
// line wrapped to width columns. For synced lyrics the current line sits in the
// middle, with earlier lines above it and later lines below.
std::vector<LyricRow> VisibleLyricRows(const Lyrics &lyrics, LyricsPlace place, int first_row,
                                       int content_rows, int width);

#endif // TUI_PLAYER_LYRICS_ROWS_H
