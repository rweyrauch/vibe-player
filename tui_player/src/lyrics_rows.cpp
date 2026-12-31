/*
 * vibe-player
 * tui_player/src/lyrics_rows.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "lyrics_rows.h"
#include "text_util.h"

#include <algorithm>

namespace
{
    // A row of a wrapped line, and how many bytes at its start have been sung
    struct Piece
    {
        std::string text;
        size_t sung = 0;
    };

    // Splits text into rows at most width columns wide, breaking at spaces. A
    // word wider than width is cut short with an ellipsis. The first `sung` bytes
    // of the text have been sung.
    std::vector<Piece> wrap(const std::string &text, size_t sung, int width)
    {
        std::vector<Piece> out;
        if (width <= 0)
            return out;
        const char *spaces = " \t\r\n";
        const auto columns = static_cast<size_t>(width);
        Piece piece;
        size_t piece_width = 0;
        size_t start = text.find_first_not_of(spaces);
        while (start != std::string::npos)
        {
            const size_t end = std::min(text.find_first_of(spaces, start), text.size());
            const std::string word = FitToColumns(text.substr(start, end - start), columns, "…");
            const size_t word_width = DisplayWidth(word);
            if (!piece.text.empty() && piece_width + 1 + word_width > columns)
            {
                out.push_back(piece);
                piece = {};
                piece_width = 0;
            }
            if (!piece.text.empty())
            {
                piece.text += ' ';
                ++piece_width;
            }
            if (sung >= end)
                piece.sung = piece.text.size() + word.size();
            else if (sung > start)
                piece.sung = piece.text.size() + std::min(sung - start, word.size());
            piece.text += word;
            piece_width += word_width;
            start = text.find_first_not_of(spaces, end);
        }
        if (!piece.text.empty() || out.empty())
            out.push_back(piece);
        return out;
    }

    // How much of the current line has been sung, up to and including the word. All of
    // it if only the line has a time.
    size_t sungBytes(const LyricLine &line, int word)
    {
        if (line.words.empty())
            return line.text.size();
        size_t bytes = 0;
        for (int i = 0; i <= word && i < static_cast<int>(line.words.size()); ++i)
            bytes += line.words[i].text.size();
        return bytes;
    }
}

LyricsPlace FindLyricsPlace(const Lyrics &lyrics, int64_t position_ms, int64_t duration_ms,
                            int content_rows, int width)
{
    if (lyrics.synced)
    {
        const int line = CurrentLyricLine(lyrics, position_ms);
        return {line, line < 0 ? -1 : CurrentLyricWord(lyrics.lines[line], position_ms)};
    }
    if (duration_ms <= 0 || width <= 0)
        return {};
    int64_t total_rows = 0;
    for (const LyricLine &line : lyrics.lines)
        total_rows += static_cast<int64_t>(wrap(line.text, 0, width).size());
    const int64_t hidden = total_rows - content_rows;
    if (hidden <= 0)
        return {};
    const int64_t pos = std::clamp<int64_t>(position_ms, 0, duration_ms);
    return {static_cast<int>(hidden * pos / duration_ms), -1};
}

std::vector<LyricRow> VisibleLyricRows(const Lyrics &lyrics, LyricsPlace place, int first_row,
                                       int content_rows, int width)
{
    std::vector<LyricRow> out;
    const int count = static_cast<int>(lyrics.lines.size());
    const int anchor = place.line;
    const int last_row = first_row + content_rows - 1;
    auto wrapped = [&](int i)
    {
        // An empty synced line is an instrumental gap; in unsynced lyrics it
        // is just a break between verses
        const LyricLine &line = lyrics.lines[i];
        if (line.text.empty() && lyrics.synced)
            return wrap("♪", std::string::npos, width);
        return wrap(line.text, i == anchor ? sungBytes(line, place.word) : std::string::npos, width);
    };

    if (!lyrics.synced)
    {
        // anchor is the number of wrapped rows scrolled past (see FindLyricsPlace)
        int skip = std::max(0, anchor);
        int row = first_row;
        for (int i = 0; i < count && row <= last_row; ++i)
            for (const Piece &piece : wrapped(i))
            {
                if (skip > 0)
                    --skip;
                else if (row <= last_row)
                    out.push_back({row++, piece.text, 0, piece.sung});
            }
        return out;
    }

    const int mid = first_row + (content_rows - 1) / 2;
    int above = mid - 1; // last free row above the current line
    int below = mid;     // first free row below it (the middle, before the first line)
    if (anchor >= 0 && anchor < count)
    {
        const auto pieces = wrapped(anchor);
        const int n = static_cast<int>(pieces.size());
        const int top = std::max(first_row, mid - (n - 1) / 2);
        for (int k = 0; k < n && top + k <= last_row; ++k)
            out.push_back({top + k, pieces[k].text, 0, pieces[k].sung});
        above = top - 1;
        below = top + n;
    }
    for (int i = anchor - 1; i >= 0 && above >= first_row; --i)
    {
        const auto pieces = wrapped(i);
        for (int k = static_cast<int>(pieces.size()) - 1; k >= 0 && above >= first_row; --k)
            out.push_back({above--, pieces[k].text, anchor - i, pieces[k].sung});
    }
    for (int i = std::max(0, anchor + 1); i < count && below <= last_row; ++i)
    {
        for (const Piece &piece : wrapped(i))
            if (below <= last_row)
                out.push_back({below++, piece.text, i - anchor, piece.sung});
    }
    return out;
}
