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

// A word, or any other part of a line, that has its own time
struct LyricWord
{
    int64_t time_ms = 0;
    std::string text; // With the space after it, if any
};

struct LyricLine
{
    int64_t time_ms = 0; // Start time; unused when the lyrics are not synced
    std::string text;    // UTF-8; may be empty (an instrumental gap)
    // Together these are the text, in order of time. Empty if only the line has a time.
    std::vector<LyricWord> words;
};

struct Lyrics
{
    bool synced = false;          // true if every line has a start time
    std::vector<LyricLine> lines; // Sorted by time_ms when synced
    std::string source;           // Where they came from, e.g. ".lrc file"
};

// Parses LRC text. Lines with one or more [mm:ss], [mm:ss.xx] or [mm:ss.xxx]
// timestamps become timed lines (one per timestamp), and <mm:ss.xx> or [mm:ss.xx]
// inside a line gives the words after it their own time. [offset:+/-ms] is applied;
// other [tag:value] lines are dropped.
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

// Index of the word of the line being sung at position_ms. Returns -1 before the
// first word, or if the words have no times.
int CurrentLyricWord(const LyricLine &line, int64_t position_ms);

// When the next line or word after position_ms starts, or nullopt if none does
std::optional<int64_t> NextLyricTime(const Lyrics &lyrics, int64_t position_ms);

// Makes lines from the entries of a SYLT frame, each a time and a text. An entry is
// a line, or a word or syllable if line breaks in the texts say where lines start.
std::vector<LyricLine> LinesFromSylt(const std::vector<LyricWord> &entries);

#endif // TUI_PLAYER_LYRICS_H
