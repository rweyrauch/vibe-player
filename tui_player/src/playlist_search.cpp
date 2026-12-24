/*
 * vibe-player
 * tui_player/src/playlist_search.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playlist_search.h"
#include "text_util.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <sstream>

#include <unicase.h>
#include <unictype.h>
#include <uninorm.h>
#include <unistr.h>

std::string FoldText(const std::string &text)
{
    // Lower case for comparing, with accents split off as characters of their own
    size_t length = 0;
    const std::unique_ptr<uint8_t, decltype(&std::free)> folded(
        u8_casefold(reinterpret_cast<const uint8_t *>(text.data()), text.size(), nullptr, UNINORM_NFKD, nullptr, &length),
        &std::free);
    if (!folded)
    {
        return text;
    }
    std::string result;
    for (size_t i = 0; i < length;)
    {
        ucs4_t character = 0;
        const int bytes = u8_mbtouc(&character, folded.get() + i, length - i);
        const bool is_apostrophe = character == U'\'' || character == U'\u2019' || character == U'\u02BC';
        if (!is_apostrophe && !uc_is_general_category(character, UC_NON_SPACING_MARK))
        {
            result.append(reinterpret_cast<const char *>(folded.get()) + i, static_cast<size_t>(bytes));
        }
        i += static_cast<size_t>(bytes);
    }
    return result;
}

PlaylistSearch::PlaylistSearch(const std::vector<TrackMetadata> &tracks)
{
    texts_.reserve(tracks.size());
    for (const TrackMetadata &track : tracks)
    {
        texts_.push_back(FoldText(SanitizeUtf8(track.artist.value_or("") + "\n" + track.title.value_or("") + "\n" +
                                               track.album.value_or("") + "\n" + track.filename)));
    }
}

void PlaylistSearch::type(const std::string &text)
{
    query_ += SafeText(text);
    update();
}

void PlaylistSearch::erase()
{
    // A character is its first byte and any continuation bytes after it
    while (!query_.empty())
    {
        const bool is_first_byte = (static_cast<unsigned char>(query_.back()) & 0xC0) != 0x80;
        query_.pop_back();
        if (is_first_byte)
        {
            break;
        }
    }
    update();
}

void PlaylistSearch::update()
{
    matches_.clear();
    std::istringstream in(FoldText(query_));
    std::vector<std::string> words;
    for (std::string word; in >> word;)
    {
        words.push_back(word);
    }
    if (words.empty())
    {
        return;
    }
    for (size_t i = 0; i < texts_.size(); ++i)
    {
        if (std::ranges::all_of(words, [&](const std::string &word) { return texts_[i].find(word) != std::string::npos; }))
        {
            matches_.push_back(i);
        }
    }
}

std::optional<size_t> PlaylistSearch::from(size_t track) const
{
    if (matches_.empty())
    {
        return std::nullopt;
    }
    const auto match = std::ranges::lower_bound(matches_, track);
    return match == matches_.end() ? matches_.front() : *match;
}

std::optional<size_t> PlaylistSearch::after(size_t track) const
{
    return from(track + 1);
}

std::optional<size_t> PlaylistSearch::before(size_t track) const
{
    if (matches_.empty())
    {
        return std::nullopt;
    }
    const auto match = std::ranges::lower_bound(matches_, track);
    return match == matches_.begin() ? matches_.back() : *(match - 1);
}
