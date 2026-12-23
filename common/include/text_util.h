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

// Returns input with invalid UTF-8 sequences, overlong encodings and UTF-16
// surrogates removed: the result is always valid UTF-8.
std::string SanitizeUtf8(const std::string &input);

// Makes text from an untrusted source (tags, file names, lyrics) safe to show
// on a terminal or write into a line-based file: SanitizeUtf8, then tabs and
// line breaks become spaces and every other control character (C0, DEL and
// C1, which includes the escape and 8-bit CSI that start terminal control
// sequences) is removed.
std::string SafeText(const std::string &input);

#endif // TEXT_UTIL_H
