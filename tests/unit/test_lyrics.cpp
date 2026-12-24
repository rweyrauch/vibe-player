/*
 * vibe-player
 * tests/unit/test_lyrics.cpp
 *
 * tui-player's lyrics: LRC parsing, finding lyrics for a track, and the line
 * being sung at a position.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "lyrics.h"
#include "make_test_media.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

namespace
{
std::vector<int64_t> Times(const Lyrics &l)
{
    std::vector<int64_t> t;
    t.reserve(l.lines.size());
    for (const auto &line : l.lines)
        t.push_back(line.time_ms);
    return t;
}
std::vector<std::string> Texts(const Lyrics &l)
{
    std::vector<std::string> t;
    t.reserve(l.lines.size());
    for (const auto &line : l.lines)
        t.push_back(line.text);
    return t;
}
} // namespace

TEST(ParseLrc, ReadsTimedLines)
{
    auto l = ParseLrc("[ar:Someone]\n[ti:Song]\n[00:01.00]First\n[00:02.50] Second \n[01:03.123]Third\n");
    ASSERT_TRUE(l);
    EXPECT_TRUE(l->synced);
    EXPECT_EQ(Times(*l), (std::vector<int64_t>{1000, 2500, 63123}));
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"First", "Second", "Third"}));
}

TEST(ParseLrc, LineEndingsOfAnyKind)
{
    for (const char *text : {"One\n\nTwo\n", "One\r\n\r\nTwo\r\n", "One\r\rTwo\r"})
    {
        auto l = ParseLrc(text);
        ASSERT_TRUE(l);
        EXPECT_EQ(Texts(*l), (std::vector<std::string>{"One", "", "Two"}));
    }
    auto timed = ParseLrc("[00:01.00]First\r[00:02.00]Second");
    ASSERT_TRUE(timed);
    EXPECT_EQ(Times(*timed), (std::vector<int64_t>{1000, 2000}));
}

TEST(ParseLrc, FractionsOfOneTwoOrThreeDigits)
{
    auto l = ParseLrc("[00:01.5]a\n[00:01.05]b\n[00:01.005]c\n[00:02]d\n[00:03:25]e\n");
    ASSERT_TRUE(l);
    EXPECT_EQ(Times(*l), (std::vector<int64_t>{1005, 1050, 1500, 2000, 3250}));
}

TEST(ParseLrc, RepeatedLinesAndSorting)
{
    auto l = ParseLrc("[00:30.00][00:10.00]Chorus\n[00:20.00]Verse\n");
    ASSERT_TRUE(l);
    EXPECT_EQ(Times(*l), (std::vector<int64_t>{10000, 20000, 30000}));
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"Chorus", "Verse", "Chorus"}));
}

TEST(ParseLrc, KeepsInstrumentalGaps)
{
    auto l = ParseLrc("[00:01.00]Words\n[00:05.00]\n[00:09.00]More\n");
    ASSERT_TRUE(l);
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"Words", "", "More"}));
}

TEST(ParseLrc, AppliesOffset)
{
    // A positive offset shows lyrics sooner; times never go below zero
    auto sooner = ParseLrc("[offset:+500]\n[00:00.20]a\n[00:02.00]b\n");
    ASSERT_TRUE(sooner);
    EXPECT_EQ(Times(*sooner), (std::vector<int64_t>{0, 1500}));
    auto later = ParseLrc("[offset:-250]\n[00:01.00]a\n");
    ASSERT_TRUE(later);
    EXPECT_EQ(Times(*later), (std::vector<int64_t>{1250}));
    auto junk = ParseLrc("[offset:soon]\n[00:01.00]a\n");
    ASSERT_TRUE(junk);
    EXPECT_EQ(Times(*junk), (std::vector<int64_t>{1000}));
}

TEST(ParseLrc, StripsWordTimings)
{
    auto l = ParseLrc("[00:01.00]<00:01.00>One <00:01.50>two <b>bold</b>\n");
    ASSERT_TRUE(l);
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"One two <b>bold</b>"}));
}

TEST(ParseLrc, PlainTextIsUnsynced)
{
    auto l = ParseLrc("\n\nFirst line\n\nSecond line\n\n");
    ASSERT_TRUE(l);
    EXPECT_FALSE(l->synced);
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"First line", "", "Second line"}));
}

TEST(ParseLrc, NothingToShow)
{
    EXPECT_FALSE(ParseLrc(""));
    EXPECT_FALSE(ParseLrc("\n  \n\t\n"));
    EXPECT_FALSE(ParseLrc("[ar:Artist]\n[ti:Title]\n"));
}

TEST(ParseLrc, ToleratesMalformedTimestamps)
{
    // None of these may throw or overflow; good lines around them still parse
    const std::string bad = "[99999999999999999999:00.00]huge minutes\n"
                            "[153722867280913:00]overflowing minutes\n"
                            "[00:123]three-digit seconds\n"
                            "[00:01.1234]four-digit fraction\n"
                            "[-1:00]negative\n"
                            "[:30]no minutes\n"
                            "[00:05.00]good\n"
                            "[00:06.00\n"
                            "[offset:99999999999999999999]\n";
    std::optional<Lyrics> l;
    ASSERT_NO_THROW(l = ParseLrc(bad));
    ASSERT_TRUE(l);
    ASSERT_TRUE(l->synced);
    EXPECT_EQ(Times(*l), (std::vector<int64_t>{5000}));
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"good"}));
}

TEST(ParseLrc, ExtremeOffsetsDoNotOverflow)
{
    const auto min = std::to_string(std::numeric_limits<int64_t>::min());
    const auto max = std::to_string(std::numeric_limits<int64_t>::max());
    auto a = ParseLrc("[offset:" + min + "]\n[00:01.00]a\n");
    ASSERT_TRUE(a);
    EXPECT_GE(a->lines[0].time_ms, 0);
    auto b = ParseLrc("[offset:" + max + "]\n[00:01.00]a\n");
    ASSERT_TRUE(b);
    EXPECT_EQ(b->lines[0].time_ms, 0);
}

TEST(CurrentLyricLine, FindsTheLineBeingSung)
{
    auto l = ParseLrc("[00:01.00]a\n[00:02.00]b\n[00:03.00]c\n");
    ASSERT_TRUE(l);
    EXPECT_EQ(CurrentLyricLine(*l, 0), -1);
    EXPECT_EQ(CurrentLyricLine(*l, 999), -1);
    EXPECT_EQ(CurrentLyricLine(*l, 1000), 0);
    EXPECT_EQ(CurrentLyricLine(*l, 1999), 0);
    EXPECT_EQ(CurrentLyricLine(*l, 2000), 1);
    EXPECT_EQ(CurrentLyricLine(*l, 600000), 2);
}

TEST(CurrentLyricLine, UnsyncedOrEmptyLyricsHaveNoCurrentLine)
{
    auto plain = ParseLrc("just words\n");
    ASSERT_TRUE(plain);
    EXPECT_EQ(CurrentLyricLine(*plain, 5000), -1);
    EXPECT_EQ(CurrentLyricLine(Lyrics{}, 5000), -1);
}

TEST(LoadLyrics, PrefersALrcFileNextToTheTrack)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("song.wav"), 200, {{"LYRICS", "from the tag"}}));
    WriteFile(dir.file("song.lrc"), "\xEF\xBB\xBF[00:01.00]from the file\n"); // with a BOM
    auto l = LoadLyrics(dir.file("song.wav"));
    ASSERT_TRUE(l);
    EXPECT_EQ(l->source, ".lrc file");
    EXPECT_TRUE(l->synced);
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"from the file"}));
}

TEST(LoadLyrics, FallsBackToTheLyricsTag)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("song.wav"), 200, {{"LYRICS", "line one\nline two"}}));
    auto l = LoadLyrics(dir.file("song.wav"));
    ASSERT_TRUE(l);
    EXPECT_FALSE(l->synced);
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"line one", "line two"}));
}

TEST(LoadLyrics, MakesLyricsSafeToPrint)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("song.wav"), 200));
    WriteFile(dir.file("song.lrc"), "[00:01.00]\x1B[2Jcleared\x07\n");
    auto l = LoadLyrics(dir.file("song.wav"));
    ASSERT_TRUE(l);
    EXPECT_EQ(Texts(*l), (std::vector<std::string>{"[2Jcleared"}));
}

TEST(LoadLyrics, NoneFound)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("song.wav"), 200));
    EXPECT_FALSE(LoadLyrics(dir.file("song.wav")));
    EXPECT_FALSE(LoadLyrics(dir.file("missing.wav")));
}
