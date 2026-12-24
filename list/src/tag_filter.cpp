/*
 * vibe-player
 * list/src/tag_filter.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "tag_filter.h"
#include "fold_text.h"
#include "text_util.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <iterator>
#include <limits>
#include <optional>

namespace
{
// The words of a text with a space around each, so that whole words can be found
// in it: " the beatles ". Empty if there are none.
std::string Words(const std::string &text)
{
    std::string words;
    for (const char ch : FoldText(SanitizeUtf8(text)))
    {
        const auto c = static_cast<unsigned char>(ch);
        if (c >= 0x80 || std::isalnum(c))
        {
            words += words.empty() ? " " : "";
            words += ch;
        }
        else if (ch == '&')
        {
            words += words.ends_with(' ') ? "and " : " and "; // Simon & Garfunkel
        }
        else if (!words.empty() && !words.ends_with(' '))
        {
            words += ' ';
        }
    }
    if (!words.empty() && !words.ends_with(' '))
    {
        words += ' ';
    }
    return words;
}

bool AddWords(const std::string &text, std::vector<std::string> &list)
{
    std::string words = Words(text);
    if (words.empty())
    {
        return false;
    }
    list.push_back(std::move(words));
    return true;
}

bool HasOneOf(const std::optional<std::string> &tag, const std::vector<std::string> &wanted)
{
    if (wanted.empty())
    {
        return true;
    }
    const std::string words = Words(tag.value_or(""));
    return std::ranges::any_of(wanted, [&](const std::string &w) { return words.find(w) != std::string::npos; });
}

// Reads a year of four digits
std::optional<int> ParseYear(const std::string &text)
{
    if (text.size() != 4 || !std::ranges::all_of(text, [](unsigned char c) { return std::isdigit(c) != 0; }))
    {
        return std::nullopt;
    }
    int year = 0;
    std::from_chars(text.data(), text.data() + text.size(), year);
    return year;
}
} // namespace

bool TagFilter::addGenre(const std::string &genre)
{
    return AddWords(genre, genres_);
}

bool TagFilter::addArtist(const std::string &artist)
{
    return AddWords(artist, artists_);
}

bool TagFilter::addYears(const std::string &years)
{
    if (years.size() == 5 && years.ends_with("0s"))
    {
        const std::optional<int> decade = ParseYear(years.substr(0, 4));
        if (decade)
        {
            years_.push_back({*decade, *decade + 9});
        }
        return decade.has_value();
    }

    const size_t dash = years.find('-');
    if (dash == std::string::npos)
    {
        const std::optional<int> year = ParseYear(years);
        if (year)
        {
            years_.push_back({*year, *year});
        }
        return year.has_value();
    }

    const std::string from = years.substr(0, dash), to = years.substr(dash + 1);
    const std::optional<int> first = from.empty() ? 1 : ParseYear(from); // 0 stands for no year in some tags
    const std::optional<int> last = to.empty() ? std::numeric_limits<int>::max() : ParseYear(to);
    if (!first || !last || *first > *last || (from.empty() && to.empty()))
    {
        return false;
    }
    years_.push_back({*first, *last});
    return true;
}

bool TagFilter::accepts(const TrackMetadata &track) const
{
    const auto in_range = [&](const YearRange &range) { return *track.year >= range.first && *track.year <= range.last; };
    return (years_.empty() || (track.year && std::ranges::any_of(years_, in_range))) &&
           HasOneOf(track.genre, genres_) && HasOneOf(track.artist, artists_);
}

std::vector<TrackMetadata> TagFilter::apply(const std::vector<TrackMetadata> &tracks) const
{
    std::vector<TrackMetadata> result;
    std::ranges::copy_if(tracks, std::back_inserter(result), [this](const TrackMetadata &track) { return accepts(track); });
    return result;
}
