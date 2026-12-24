/*
 * vibe-player
 * tests/unit/test_playlist_view.cpp
 *
 * Moving through tui-player's playlist view, and finding what was clicked.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playlist_view.h"

#include <gtest/gtest.h>

TEST(PlaylistView, CursorStopsAtBothEnds)
{
    EXPECT_EQ(MoveCursor(5, 1, 30), 6u);
    EXPECT_EQ(MoveCursor(5, -1, 30), 4u);
    EXPECT_EQ(MoveCursor(0, -1, 30), 0u);
    EXPECT_EQ(MoveCursor(29, 1, 30), 29u);
    EXPECT_EQ(MoveCursor(5, -10, 30), 0u);
    EXPECT_EQ(MoveCursor(25, 10, 30), 29u);
    EXPECT_EQ(MoveCursor(3, 10, 0), 0u);
}

TEST(PlaylistView, ScrollsJustEnoughToShowTheCursor)
{
    PlaylistPosition position{12, 0};
    ScrollToCursor(position, 30, 10);
    EXPECT_EQ(position.scroll, 3u);
    position.cursor = 5; // still in view
    ScrollToCursor(position, 30, 10);
    EXPECT_EQ(position.scroll, 3u);
    position.cursor = 1;
    ScrollToCursor(position, 30, 10);
    EXPECT_EQ(position.scroll, 1u);
    // No empty rows at the end after the window grows
    position = {29, 20};
    ScrollToCursor(position, 30, 25);
    EXPECT_EQ(position.scroll, 5u);
    ScrollToCursor(position, 30, 40);
    EXPECT_EQ(position.scroll, 0u);
}

TEST(PlaylistView, WheelMovesTheCursorOnlyAtTheEdge)
{
    PlaylistPosition position{5, 0};
    ScrollRows(position, 3, 30, 10);
    EXPECT_EQ(position.scroll, 3u);
    EXPECT_EQ(position.cursor, 5u);
    ScrollRows(position, 3, 30, 10);
    EXPECT_EQ(position.scroll, 6u);
    EXPECT_EQ(position.cursor, 6u);
    ScrollRows(position, 100, 30, 10);
    EXPECT_EQ(position.scroll, 20u);
    EXPECT_EQ(position.cursor, 20u);
    position.cursor = 29;
    ScrollRows(position, -100, 30, 10);
    EXPECT_EQ(position.scroll, 0u);
    EXPECT_EQ(position.cursor, 9u);
}

TEST(PlaylistView, WheelDoesNothingWhenEverythingIsVisible)
{
    PlaylistPosition position{2, 0};
    ScrollRows(position, 3, 5, 10);
    EXPECT_EQ(position.scroll, 0u);
    EXPECT_EQ(position.cursor, 2u);
    position = {0, 0};
    ScrollRows(position, 3, 0, 10);
    EXPECT_EQ(position.cursor, 0u);
}

TEST(PlaylistView, FindsTheTrackOnARow)
{
    const PlaylistPosition position{0, 7};
    EXPECT_EQ(TrackOnRow(position, 0, 30, 10), 7u);
    EXPECT_EQ(TrackOnRow(position, 9, 30, 10), 16u);
    EXPECT_EQ(TrackOnRow(position, 10, 30, 10), std::nullopt); // the bottom border
    EXPECT_EQ(TrackOnRow(position, -1, 30, 10), std::nullopt); // the top border
    EXPECT_EQ(TrackOnRow({0, 0}, 3, 3, 10), std::nullopt);     // an empty row
}

TEST(PlaylistView, FindsTheTimeOnTheProgressBar)
{
    const ProgressBar bar = ProgressBarPlace(100);
    EXPECT_EQ(bar.width, 80);
    EXPECT_EQ(bar.column, 10);
    const long long duration = 78000; // one second for each cell
    EXPECT_EQ(ProgressBarTime(bar, 9, duration), std::nullopt);
    EXPECT_EQ(ProgressBarTime(bar, 10, duration), 0);
    EXPECT_EQ(ProgressBarTime(bar, 11, duration), 0);
    EXPECT_EQ(ProgressBarTime(bar, 50, duration), 39000);
    EXPECT_EQ(ProgressBarTime(bar, 88, duration), 77000);
    EXPECT_EQ(ProgressBarTime(bar, 89, duration), 77000);
    EXPECT_EQ(ProgressBarTime(bar, 90, duration), std::nullopt);
    EXPECT_EQ(ProgressBarTime(bar, 50, 0), std::nullopt);
    EXPECT_EQ(ProgressBarTime(ProgressBarPlace(5), 2, duration), std::nullopt);
}
