/*
 * vibe-player
 * tui_player/src/playlist_view.h
 *
 * Moving through tui-player's playlist view, and which track or place in the
 * song a mouse click is on.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYLIST_VIEW_H
#define PLAYLIST_VIEW_H

#include <cstddef>
#include <optional>

struct PlaylistPosition
{
    size_t cursor = 0; // the selected track
    size_t scroll = 0; // the track on the first row
};

// Moves the selection by a number of tracks, stopping at either end
size_t MoveCursor(size_t cursor, long tracks, size_t playlist_size);

// Scrolls as little as needed to have the selected track among the visible rows
void ScrollToCursor(PlaylistPosition &position, size_t playlist_size, int visible_rows);

// Scrolls by a number of rows, stopping at either end. The selection stays on
// its track until that would leave the view, and then moves along with the edge.
void ScrollRows(PlaylistPosition &position, long rows, size_t playlist_size, int visible_rows);

// The track shown on a row, counted from 0 below the top border; none on an
// empty row or outside the view
std::optional<size_t> TrackOnRow(const PlaylistPosition &position, int row, size_t playlist_size, int visible_rows);

// Where the progress bar is on a terminal: its brackets are at column and
// column + width - 1. No bar fits if width is less than 3.
struct ProgressBar
{
    int column = 0;
    int width = 0;
};
ProgressBar ProgressBarPlace(int terminal_columns);

// The time in the song at a column of the terminal, in milliseconds; none
// beside the bar or if the duration isn't known
std::optional<long long> ProgressBarTime(const ProgressBar &bar, int column, long long duration_ms);

#endif // PLAYLIST_VIEW_H
