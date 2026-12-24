/*
 * vibe-player
 * common/include/text_util.h
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TEXT_UTIL_H
#define TEXT_UTIL_H

#include <string>
#include <vector>

// Returns input with invalid UTF-8 sequences, overlong encodings and UTF-16
// surrogates removed: the result is always valid UTF-8.
std::string SanitizeUtf8(const std::string &input);

// Makes text from an untrusted source (tags, file names, lyrics) safe to show
// on a terminal or write into a line-based file: SanitizeUtf8, then tabs and
// line breaks become spaces and every other control character (C0, DEL and
// C1, which includes the escape and 8-bit CSI that start terminal control
// sequences) is removed.
std::string SafeText(const std::string &input);

// The number of terminal columns the text takes up: most characters take one,
// East Asian wide characters and most emoji two, and combining marks none.
// Invalid UTF-8 is dropped first, as SanitizeUtf8 does.
size_t DisplayWidth(const std::string &text);

// Shortens text to at most max_columns terminal columns without splitting a
// character. When something is cut, the result ends with ellipsis, and the
// ellipsis counts toward max_columns; if even the ellipsis doesn't fit, the
// text is cut without one. The result is always valid UTF-8.
std::string FitToColumns(const std::string &text, size_t max_columns,
                         const std::string &ellipsis = "...");

// FitToColumns, then pads with spaces to exactly `columns` columns.
std::string PadToColumns(const std::string &text, size_t columns,
                         const std::string &ellipsis = "...");

// Breaks text into lines of at most max_columns terminal columns, between words
// where possible. Line breaks in the text stay.
std::vector<std::string> WrapText(const std::string &text, size_t max_columns);

#endif // TEXT_UTIL_H
