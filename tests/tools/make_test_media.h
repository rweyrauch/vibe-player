/*
 * vibe-player
 * tests/tools/make_test_media.h
 *
 * Writes short silent WAV files with tags, for the tests.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef MAKE_TEST_MEDIA_H
#define MAKE_TEST_MEDIA_H

#include <map>
#include <string>

// Writes a silent 16-bit mono 8 kHz WAV file of duration_ms, then sets the
// given tags (TagLib property names: TITLE, ARTIST, ALBUM, GENRE, DATE,
// LYRICS, ...). Returns false on any error.
bool WriteTestWav(const std::string &path, int duration_ms,
                  const std::map<std::string, std::string> &tags = {});

#endif // MAKE_TEST_MEDIA_H
