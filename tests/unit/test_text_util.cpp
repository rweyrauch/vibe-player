/*
 * vibe-player
 * tests/unit/test_text_util.cpp
 *
 * SanitizeUtf8 and SafeText: text from tags, file names and lyrics must be
 * valid UTF-8 (JSON requires it) and safe to print on a terminal.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "text_util.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

TEST(SanitizeUtf8, KeepsAsciiAndValidMultibyte)
{
    EXPECT_EQ(SanitizeUtf8("Hello, world"), "Hello, world");
    EXPECT_EQ(SanitizeUtf8("Bj\xC3\xB6rk"), "Bj\xC3\xB6rk");              // ö (2 bytes)
    EXPECT_EQ(SanitizeUtf8("\xE2\x82\xAC 5"), "\xE2\x82\xAC 5");            // € (3 bytes)
    EXPECT_EQ(SanitizeUtf8("\xF0\x9F\x8E\xB5"), "\xF0\x9F\x8E\xB5");        // 🎵 (4 bytes)
    EXPECT_EQ(SanitizeUtf8("\xED\x9F\xBF"), "\xED\x9F\xBF");                // U+D7FF, just below the surrogates
    EXPECT_EQ(SanitizeUtf8("\xF4\x8F\xBF\xBF"), "\xF4\x8F\xBF\xBF");        // U+10FFFF, the last code point
    EXPECT_EQ(SanitizeUtf8(""), "");
}

TEST(SanitizeUtf8, DropsInvalidBytes)
{
    EXPECT_EQ(SanitizeUtf8("caf\xE9"), "caf");             // Latin-1 é
    EXPECT_EQ(SanitizeUtf8("a\x80" "b"), "ab");            // lone continuation byte
    EXPECT_EQ(SanitizeUtf8("a\xFF\xFE" "b"), "ab");        // never valid
    EXPECT_EQ(SanitizeUtf8("x\xE2\x82"), "x");             // truncated 3-byte sequence
    EXPECT_EQ(SanitizeUtf8("\xC3"), "");                   // truncated 2-byte sequence
    EXPECT_EQ(SanitizeUtf8("\xF5\x80\x80\x80"), "");       // beyond U+10FFFF
    EXPECT_EQ(SanitizeUtf8("\xF4\x90\x80\x80"), "");       // U+110000
}

TEST(SanitizeUtf8, DropsOverlongEncodings)
{
    EXPECT_EQ(SanitizeUtf8("\xC0\xAF"), "");          // '/' in 2 bytes
    EXPECT_EQ(SanitizeUtf8("\xE0\x80\xAF"), "");      // '/' in 3 bytes
    EXPECT_EQ(SanitizeUtf8("\xF0\x80\x80\xAF"), "");  // '/' in 4 bytes
}

TEST(SanitizeUtf8, DropsUtf16Surrogates)
{
    // U+D800 to U+DFFF are not characters; strict UTF-8 decoders (including
    // nlohmann::json's) reject them
    EXPECT_EQ(SanitizeUtf8("a\xED\xA0\x80" "b"), "ab");
    EXPECT_EQ(SanitizeUtf8("\xED\xBF\xBF"), "");
}

TEST(SanitizeUtf8, OutputIsAlwaysAcceptedByJson)
{
    // Every possible two-byte input, plus a few longer ones, must give a string
    // json::dump accepts (it throws on invalid UTF-8)
    for (int a = 0; a < 256; a++)
    {
        for (int b = 0; b < 256; b++)
        {
            std::string s{static_cast<char>(a), static_cast<char>(b), '\xA0', '\x80'};
            nlohmann::json j = SanitizeUtf8(s);
            EXPECT_NO_THROW(j.dump()) << "bytes " << a << " " << b;
        }
    }
}

TEST(SafeText, TurnsLineBreaksAndTabsIntoSpaces)
{
    EXPECT_EQ(SafeText("one\ntwo\r\nthree\tfour"), "one two  three four");
}

TEST(SafeText, RemovesControlCharacters)
{
    EXPECT_EQ(SafeText("\x1B[31mred\x1B[0m"), "[31mred[0m");  // ESC removed
    EXPECT_EQ(SafeText("bell\x07"), "bell");
    EXPECT_EQ(SafeText("del\x7F"), "del");
    EXPECT_EQ(SafeText("csi\xC2\x9B" "2J"), "csi2J");          // 8-bit CSI (U+009B)
    EXPECT_EQ(SafeText("nul\0x"), "nul");                       // C string stops at NUL
    EXPECT_EQ(SafeText(std::string("a\0b", 3)), "ab");
}

TEST(SafeText, KeepsPrintableText)
{
    EXPECT_EQ(SafeText("AC/DC - Back in Black (1980)"), "AC/DC - Back in Black (1980)");
    EXPECT_EQ(SafeText("Sigur R\xC3\xB3s"), "Sigur R\xC3\xB3s");
    EXPECT_EQ(SafeText("no\xC2\xA0" "break"), "no\xC2\xA0" "break");  // U+00A0 is printable
}

TEST(SafeText, AlsoSanitizesUtf8)
{
    EXPECT_EQ(SafeText("caf\xE9\x1B"), "caf");
}
