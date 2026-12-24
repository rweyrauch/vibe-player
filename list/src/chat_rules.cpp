/*
 * vibe-player
 * list/src/chat_rules.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "chat_rules.h"
#include "text_util.h"

#include <algorithm>
#include <array>
#include <optional>
#include <sstream>
#include <string_view>
#include <utility>

namespace
{
constexpr std::array<std::string_view, 7> kNames = {"tracks", "duration", "max-per-artist", "spread-artists",
                                                   "genre",  "artist",   "year"};

// The parts between the semicolons, without spaces around them
std::vector<std::string> Split(const std::string &text)
{
    std::vector<std::string> parts;
    std::istringstream in(text);
    std::string part;
    while (std::getline(in, part, ';'))
    {
        const size_t begin = part.find_first_not_of(' ');
        if (begin != std::string::npos)
        {
            parts.push_back(part.substr(begin, part.find_last_not_of(' ') - begin + 1));
        }
    }
    return parts;
}

std::string JoinWithOr(const std::vector<std::string> &values)
{
    std::string text;
    for (const std::string &value : values)
    {
        text += (text.empty() ? "" : " or ") + SafeText(value);
    }
    return text;
}
} // namespace

bool ChatRules::exists(const std::string &name)
{
    return std::ranges::find(kNames, name) != kNames.end();
}

bool ChatRules::set(const std::string &name, const std::string &value, std::string &problem)
{
    const bool off = value == "off";
    if (name == "tracks" || name == "max-per-artist")
    {
        const std::optional<size_t> count = off ? std::optional<size_t>(0) : ParseTrackCount(value);
        if (!count)
        {
            problem = "Give a number from 1 to 10000, or off, such as: /" + name + (name == "tracks" ? " 20" : " 2");
            return false;
        }
        if (name == "tracks")
        {
            length = {*count, 0};
        }
        else
        {
            variety.max_per_artist = *count;
        }
        return true;
    }
    if (name == "duration")
    {
        const std::optional<int64_t> duration = off ? std::optional<int64_t>(0) : ParsePlayingTime(value);
        if (!duration)
        {
            problem = "Give a number of minutes, a time such as 1h30m, or off, such as: /duration 2h";
            return false;
        }
        length = {0, *duration};
        return true;
    }
    if (name == "spread-artists")
    {
        if (!off && value != "on" && !value.empty())
        {
            problem = "Give on or off, such as: /spread-artists on";
            return false;
        }
        variety.spread_artists = !off;
        return true;
    }

    std::vector<std::string> values = off ? std::vector<std::string>() : Split(value);
    TagFilter check;
    const bool valid = std::ranges::all_of(values, [&](const std::string &one)
                                           { return name == "genre"    ? check.addGenre(one)
                                                    : name == "artist" ? check.addArtist(one)
                                                                       : check.addYears(one); });
    if (!valid || (values.empty() && !off))
    {
        problem = name == "year" ? "Give a year, a range such as 1980-1989 or 2010-, a decade such as 1980s, or off"
                                 : "Give one or more names with ; between them, or off, such as: /" + name +
                                       (name == "genre" ? " rock; jazz" : " Lou Reed; David Bowie");
        return false;
    }
    (name == "genre" ? genres : name == "artist" ? artists : years) = std::move(values);
    return true;
}

TagFilter ChatRules::filter() const
{
    TagFilter filter;
    for (const std::string &genre : genres)
    {
        filter.addGenre(genre);
    }
    for (const std::string &artist : artists)
    {
        filter.addArtist(artist);
    }
    for (const std::string &range : years)
    {
        filter.addYears(range);
    }
    return filter;
}

std::vector<std::string> ChatRules::describe() const
{
    std::vector<std::string> parts;
    if (length.tracks > 0)
    {
        parts.push_back(std::to_string(length.tracks) + (length.tracks == 1 ? " track" : " tracks"));
    }
    if (length.duration_ms > 0)
    {
        parts.push_back(DescribePlayingTime(length.duration_ms));
    }
    if (variety.max_per_artist > 0)
    {
        parts.push_back("at most " + std::to_string(variety.max_per_artist) + " per artist");
    }
    if (variety.spread_artists)
    {
        parts.emplace_back("artists apart");
    }
    if (!genres.empty())
    {
        parts.push_back("genre: " + JoinWithOr(genres));
    }
    if (!artists.empty())
    {
        parts.push_back("artist: " + JoinWithOr(artists));
    }
    if (!years.empty())
    {
        parts.push_back("year: " + JoinWithOr(years));
    }
    return parts;
}
