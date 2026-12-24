/*
 * vibe-player
 * common/include/fold_text.h
 *
 * Prepares text for searching.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef FOLD_TEXT_H
#define FOLD_TEXT_H

#include <string>

// Text without what doesn't matter in a search: case, accents and apostrophes.
// The input must be valid UTF-8.
std::string FoldText(const std::string &text);

#endif // FOLD_TEXT_H
