/*
 * vibe-player
 * tests/unit/test_lyrics_rows.cpp
 *
 * The rows of the lyrics view: wrapping, the current line in the middle, and
 * how much of it has been sung.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "lyrics_rows.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
// Rows such as "3 One |two": the row, and a bar where the sung part ends
std::vector<std::string> Rows(const std::vector<LyricRow> &rows)
{
    std::vector<std::string> out;
    out.reserve(rows.size());
    for (const LyricRow &r : rows)
        out.push_back(std::to_string(r.row) + " " + r.text.substr(0, r.sung) + "|" + r.text.substr(r.sung));
    return out;
}
using Strings = std::vector<std::string>;
} // namespace

TEST(VisibleLyricRows, CurrentLineInTheMiddle)
{
    const auto l = ParseLrc("[00:01.00]a\n[00:02.00]b\n[00:03.00]\n[00:04.00]d\n");
    EXPECT_EQ(Rows(VisibleLyricRows(*l, {1, -1}, 1, 3, 20)), (Strings{"2 b|", "1 a|", "3 ♪|"}));
    EXPECT_EQ(Rows(VisibleLyricRows(*l, {-1, -1}, 1, 3, 20)), (Strings{"2 a|", "3 b|"}));
}

TEST(VisibleLyricRows, ShowsHowFarTheLineHasBeenSung)
{
    const auto l = ParseLrc("[00:01.00]<00:01.50>Some <00:02.00>won<00:02.20>der<00:02.40>ful <00:03.00>words\n");
    auto at = [&](int word) { return Rows(VisibleLyricRows(*l, {0, word}, 0, 1, 40)); };
    EXPECT_EQ(at(-1), (Strings{"0 |Some wonderful words"}));
    EXPECT_EQ(at(0), (Strings{"0 Some| wonderful words"}));
    EXPECT_EQ(at(1), (Strings{"0 Some won|derful words"}));
    EXPECT_EQ(at(3), (Strings{"0 Some wonderful| words"}));
    EXPECT_EQ(at(4), (Strings{"0 Some wonderful words|"}));
}

TEST(VisibleLyricRows, SungPartGoesOnAcrossWrappedRows)
{
    const auto l = ParseLrc("[00:01.00]<00:01.00>One  <00:02.00>two <00:03.00>three <00:04.00>four\n");
    EXPECT_EQ(Rows(VisibleLyricRows(*l, {0, 1}, 0, 3, 8)), (Strings{"0 One two|", "1 |three", "2 |four"}));
    EXPECT_EQ(Rows(VisibleLyricRows(*l, {0, 2}, 0, 3, 8)), (Strings{"0 One two|", "1 three|", "2 |four"}));
    // A word that doesn't fit is cut short
    EXPECT_EQ(Rows(VisibleLyricRows(*l, {0, 2}, 0, 4, 4)), (Strings{"0 One|", "1 two|", "2 thr…|", "3 |four"}));
}

TEST(FindLyricsPlace, FollowsLinesAndWords)
{
    const auto l = ParseLrc("[00:01.00]<00:01.00>a <00:02.00>b\n[00:03.00]c\n");
    EXPECT_EQ(FindLyricsPlace(*l, 0, 9000, 5, 20), (LyricsPlace{-1, -1}));
    EXPECT_EQ(FindLyricsPlace(*l, 1000, 9000, 5, 20), (LyricsPlace{0, 0}));
    EXPECT_EQ(FindLyricsPlace(*l, 2000, 9000, 5, 20), (LyricsPlace{0, 1}));
    EXPECT_EQ(FindLyricsPlace(*l, 3000, 9000, 5, 20), (LyricsPlace{1, -1}));
}

TEST(FindLyricsPlace, UnsyncedLyricsScrollWithTheSong)
{
    const auto l = ParseLrc("a\nb\nc\nd\n");
    EXPECT_EQ(FindLyricsPlace(*l, 0, 1000, 2, 20).line, 0);
    EXPECT_EQ(FindLyricsPlace(*l, 500, 1000, 2, 20).line, 1);
    EXPECT_EQ(FindLyricsPlace(*l, 1000, 1000, 2, 20).line, 2);
    EXPECT_EQ(Rows(VisibleLyricRows(*l, {2, -1}, 0, 2, 20)), (Strings{"0 c|", "1 d|"}));
}
