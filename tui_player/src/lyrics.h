/*
 * vibe-player
 * tui_player/src/lyrics.h
 *
 * Lyrics for the track being played: LRC parsing and loading from local
 * sources (a .lrc file next to the track, or tags embedded in the file).
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TUI_PLAYER_LYRICS_H
#define TUI_PLAYER_LYRICS_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct LyricLine
{
    int64_t time_ms = 0; // Start time; unused when the lyrics are not synced
    std::string text;    // UTF-8; may be empty (an instrumental gap)
};

struct Lyrics
{
    bool synced = false;          // true if every line has a start time
    std::vector<LyricLine> lines; // Sorted by time_ms when synced
    std::string source;           // Where they came from, e.g. ".lrc file"
};

// Parses LRC text. Lines with one or more [mm:ss], [mm:ss.xx] or [mm:ss.xxx]
// timestamps become timed lines (one per timestamp); [offset:+/-ms] is applied;
// other [tag:value] lines and inline <mm:ss.xx> word timings are dropped.
// Text with no timestamps is returned as unsynced lines. Returns nullopt if the
// text contains no lyrics at all.
std::optional<Lyrics> ParseLrc(const std::string &text);

// Looks for lyrics for an audio file, in order:
//   1. a .lrc file with the same name next to it
//   2. an ID3v2 SYLT frame with millisecond timestamps (MP3)
//   3. the LYRICS or UNSYNCEDLYRICS tag (ID3v2 USLT, Xiph comments, MP4 (c)lyr),
//      parsed as LRC so timed lyrics stored in a tag stay synced
// Returns nullopt if none is found.
std::optional<Lyrics> LoadLyrics(const std::string &audio_path);

// Index of the line being sung at position_ms: the last line whose start time is
// <= position_ms. Returns -1 before the first line or for unsynced lyrics.
int CurrentLyricLine(const Lyrics &lyrics, int64_t position_ms);

#endif // TUI_PLAYER_LYRICS_H
