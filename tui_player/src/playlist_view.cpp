/*
 * vibe-player
 * tui_player/src/playlist_view.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playlist_view.h"

#include <algorithm>

namespace
{
size_t VisibleRows(int rows)
{
    return static_cast<size_t>(std::max(1, rows));
}

size_t LastScroll(size_t playlist_size, size_t visible)
{
    return playlist_size > visible ? playlist_size - visible : 0;
}

// value + change, from 0 to last
size_t MoveWithin(size_t value, long change, size_t last)
{
    value = std::min(value, last);
    if (change < 0)
    {
        return value - std::min(value, static_cast<size_t>(-change));
    }
    return value + std::min(last - value, static_cast<size_t>(change));
}
} // namespace

size_t MoveCursor(size_t cursor, long tracks, size_t playlist_size)
{
    return playlist_size == 0 ? 0 : MoveWithin(cursor, tracks, playlist_size - 1);
}

void ScrollToCursor(PlaylistPosition &position, size_t playlist_size, int visible_rows)
{
    const size_t visible = VisibleRows(visible_rows);
    if (position.cursor < position.scroll)
    {
        position.scroll = position.cursor;
    }
    else if (position.cursor >= position.scroll + visible)
    {
        position.scroll = position.cursor - visible + 1;
    }
    position.scroll = std::min(position.scroll, LastScroll(playlist_size, visible));
}

void ScrollRows(PlaylistPosition &position, long rows, size_t playlist_size, int visible_rows)
{
    if (playlist_size == 0)
    {
        return;
    }
    const size_t visible = VisibleRows(visible_rows);
    position.scroll = MoveWithin(position.scroll, rows, LastScroll(playlist_size, visible));
    const size_t last_visible = std::min(position.scroll + visible, playlist_size) - 1;
    position.cursor = std::clamp(position.cursor, position.scroll, last_visible);
}

std::optional<size_t> TrackOnRow(const PlaylistPosition &position, int row, size_t playlist_size, int visible_rows)
{
    if (row < 0 || row >= visible_rows)
    {
        return std::nullopt;
    }
    const size_t track = position.scroll + static_cast<size_t>(row);
    return track < playlist_size ? std::optional(track) : std::nullopt;
}

ProgressBar ProgressBarPlace(int terminal_columns)
{
    // 80% of the terminal, up to 80 columns
    ProgressBar bar;
    bar.width = std::min({static_cast<int>(terminal_columns * 0.8), 80, terminal_columns - 4});
    bar.column = (terminal_columns - bar.width) / 2;
    return bar;
}

std::optional<long long> ProgressBarTime(const ProgressBar &bar, int column, long long duration_ms)
{
    const int cells = bar.width - 2; // between the brackets
    if (cells < 1 || duration_ms <= 0 || column < bar.column || column >= bar.column + bar.width)
    {
        return std::nullopt;
    }
    // The brackets count as the cells next to them. The last cell starts before
    // the end, so a click there still plays a bit of the song.
    const int cell = std::clamp(column - bar.column - 1, 0, cells - 1);
    return (duration_ms * cell + cells - 1) / cells; // rounded up, to fill the bar up to the click
}
