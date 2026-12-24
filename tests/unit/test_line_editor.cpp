/*
 * vibe-player
 * tests/unit/test_line_editor.cpp
 *
 * The line typed in the chat of vibe-playlist.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "line_editor.h"

#include <gtest/gtest.h>

TEST(LineEditor, EditsWholeCharacters)
{
    LineEditor line;
    line.type("caf\u00e9");
    line.left();
    line.type("\u7d42");
    EXPECT_EQ(line.text(), "caf\u7d42\u00e9");
    line.eraseBefore();
    line.eraseAfter();
    line.eraseAfter(); // Nothing there
    EXPECT_EQ(line.text(), "caf");
    line.home();
    line.left();
    line.eraseBefore();
    line.eraseAfter();
    line.right();
    line.type("-");
    line.end();
    line.right();
    line.type("!");
    EXPECT_EQ(line.text(), "a-f!");
}

TEST(LineEditor, BringsBackEarlierLines)
{
    LineEditor line;
    line.earlier(); // There is none
    line.type("one");
    EXPECT_EQ(line.take(), "one");
    line.type("two");
    line.take();
    line.type("two");
    line.take(); // Remembered once
    EXPECT_EQ(line.take(), "");
    line.type("thr");
    line.earlier();
    EXPECT_EQ(line.text(), "two");
    line.earlier();
    line.earlier();
    EXPECT_EQ(line.text(), "one");
    line.later();
    line.later();
    line.later();
    EXPECT_EQ(line.text(), "thr");
    line.type("ee");
    EXPECT_EQ(line.text(), "three");
}

TEST(LineEditor, StartsWithTheLinesOfAnEarlierChat)
{
    LineEditor line;
    line.remember({"one", "two"});
    line.type("yes");
    EXPECT_EQ(line.take(false), "yes");
    line.earlier();
    EXPECT_EQ(line.text(), "two");
    line.earlier();
    EXPECT_EQ(line.text(), "one");
}

TEST(LineEditor, ShowsThePartWithTheCursor)
{
    LineEditor line;
    line.type("0123456789");
    EXPECT_EQ(line.view(20).text, "0123456789");
    EXPECT_EQ(line.view(20).cursor_column, 10u);
    EXPECT_EQ(line.view(5).text, "6789"); // and room for the cursor
    EXPECT_EQ(line.view(5).cursor_column, 4u);
    line.home();
    EXPECT_EQ(line.view(5).text, "01234");
    EXPECT_EQ(line.view(5).cursor_column, 0u);
    EXPECT_EQ(line.view(0).text, "");
    line.clear();
    line.type("\u7d42\u7d42\u7d42"); // two columns each
    EXPECT_EQ(line.view(5).text, "\u7d42\u7d42");
    EXPECT_EQ(line.view(5).cursor_column, 4u);
    line.clear();
    line.type("abe\u0301"); // the accent takes no room of its own
    EXPECT_EQ(line.view(3).text, "be\u0301");
    EXPECT_EQ(line.view(3).cursor_column, 2u);
}

// Measuring all of it again for each character took minutes for this much
TEST(LineEditor, ShowsTheEndOfAVeryLongText)
{
    LineEditor line;
    line.type(std::string(200'000, 'a') + "xyz");
    EXPECT_EQ(line.view(5).text, "axyz");
    EXPECT_EQ(line.view(5).cursor_column, 4u);
    line.home();
    EXPECT_EQ(line.view(5).text, "aaaaa");
}
