/*
 * vibe-player
 * list/src/library_tools.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "library_tools.h"

#include <cmath>
#include <cstdint>

#include <spdlog/spdlog.h>
#include <algorithm>
#include <map>

using json = nlohmann::json;

namespace
{
    constexpr int DEFAULT_MAX_RESULTS = 50;
    constexpr int MAX_MAX_RESULTS = 200;
    constexpr size_t OVERVIEW_LIST_LIMIT = 300;

    const char *RESULT_FORMAT =
        " Returns {\"total_matches\", \"returned\", \"tracks\"}, where each track has its library "
        "\"index\" plus whichever of \"title\", \"artist\", \"album\", \"genre\" and \"year\" are tagged. "
        "Results are in library order, not ranked. When total_matches exceeds returned, narrow the "
        "query or raise max_results.";

    json maxResultsSchema()
    {
        return {
            {"type", "integer"},
            {"description", "Maximum number of tracks to return (1-200, default 50)."},
            {"minimum", 1},
            {"maximum", MAX_MAX_RESULTS}};
    }

    json textSearchSpec(const std::string &name, const std::string &field,
                        const std::string &description, const std::string &field_description)
    {
        return {
            {"name", name},
            {"description", description + RESULT_FORMAT},
            {"input_schema", {
                {"type", "object"},
                {"properties", {
                    {field, {{"type", "string"}, {"description", field_description}}},
                    {"max_results", maxResultsSchema()}}},
                {"required", json::array({field})},
                {"additionalProperties", false}}}};
    }

    // Reads a number the model sent, clamped to [lo, hi]. Converting a double
    // outside int's range straight to int is undefined, so clamp it as a
    // double first; fractions are dropped.
    int clampedInt(const json &value, int lo, int hi)
    {
        if (value.is_number_unsigned())
        {
            const auto v = value.get<uint64_t>();
            return v > static_cast<uint64_t>(hi) ? hi : std::max(lo, static_cast<int>(v));
        }
        if (value.is_number_integer())
        {
            return static_cast<int>(std::clamp<int64_t>(value.get<int64_t>(), lo, hi));
        }
        const double v = value.get<double>();
        if (std::isnan(v))
            return lo;
        return static_cast<int>(std::clamp(v, static_cast<double>(lo), static_cast<double>(hi)));
    }

    size_t maxResults(const json &input)
    {
        int n = DEFAULT_MAX_RESULTS;
        if (input.contains("max_results") && input["max_results"].is_number())
        {
            n = clampedInt(input["max_results"], 1, MAX_MAX_RESULTS);
        }
        return static_cast<size_t>(std::clamp(n, 1, MAX_MAX_RESULTS));
    }

    std::string requiredString(const json &input, const std::string &key)
    {
        if (!input.contains(key) || !input[key].is_string() || input[key].get<std::string>().empty())
        {
            throw std::invalid_argument("'" + key + "' must be a non-empty string");
        }
        return input[key].get<std::string>();
    }

    // Years far outside any library's range search the same as the nearest
    // of these, so clamping changes no result
    constexpr int MIN_YEAR = -9999;
    constexpr int MAX_YEAR = 9999;

    int requiredYear(const json &input, const std::string &key)
    {
        if (!input.contains(key) || !input[key].is_number())
        {
            throw std::invalid_argument("'" + key + "' must be a number");
        }
        return clampedInt(input[key], MIN_YEAR, MAX_YEAR);
    }

    json trackJson(size_t index, const TrackMetadata &t)
    {
        json j = {{"index", index}, {"title", t.title ? *t.title : t.filename}};
        if (t.artist)
            j["artist"] = *t.artist;
        if (t.album)
            j["album"] = *t.album;
        if (t.genre)
            j["genre"] = *t.genre;
        if (t.year)
            j["year"] = *t.year;
        return j;
    }

    json resultJson(const SearchResult &result, const LibrarySearch &search)
    {
        json tracks = json::array();
        for (size_t idx : result.track_indices)
        {
            tracks.push_back(trackJson(idx, search.track(idx)));
        }
        return {
            {"total_matches", result.total_matches},
            {"returned", result.track_indices.size()},
            {"tracks", tracks}};
    }

    json truncatedList(const std::vector<std::string> &items)
    {
        size_t n = std::min(items.size(), OVERVIEW_LIST_LIMIT);
        return json(std::vector<std::string>(items.begin(), items.begin() + n));
    }

    json overview(const LibrarySearch &search)
    {
        size_t with_genre = 0, with_year = 0, with_artist = 0;
        int min_year = 0, max_year = 0;
        std::map<std::string, size_t> genre_counts;

        for (size_t i = 0; i < search.size(); i++)
        {
            const auto &t = search.track(i);
            if (t.artist)
                with_artist++;
            if (t.genre)
            {
                with_genre++;
                genre_counts[*t.genre]++;
            }
            if (t.year && *t.year > 0)
            {
                if (with_year == 0 || *t.year < min_year)
                    min_year = *t.year;
                if (with_year == 0 || *t.year > max_year)
                    max_year = *t.year;
                with_year++;
            }
        }

        // Genres sorted by track count, most common first
        std::vector<std::pair<std::string, size_t>> genres(genre_counts.begin(), genre_counts.end());
        std::sort(genres.begin(), genres.end(),
                  [](const auto &a, const auto &b)
                  { return a.second > b.second; });
        json genre_list = json::array();
        for (size_t i = 0; i < genres.size() && i < OVERVIEW_LIST_LIMIT; i++)
        {
            genre_list.push_back({{"genre", genres[i].first}, {"tracks", genres[i].second}});
        }

        auto artists = search.getUniqueArtists();

        json result = {
            {"total_tracks", search.size()},
            {"tracks_with_artist_tag", with_artist},
            {"tracks_with_genre_tag", with_genre},
            {"tracks_with_year_tag", with_year},
            {"unique_artists", artists.size()},
            {"unique_genres", genre_counts.size()},
            {"unique_albums", search.getUniqueAlbums().size()},
            {"genres", genre_list},
            {"artists", truncatedList(artists)}};
        if (with_year > 0)
        {
            result["year_range"] = {min_year, max_year};
        }
        if (artists.size() > OVERVIEW_LIST_LIMIT)
        {
            result["artists_note"] = "Alphabetical list truncated to the first " +
                                     std::to_string(OVERVIEW_LIST_LIMIT) +
                                     " artists; use search_by_artist to check others.";
        }
        return result;
    }
}

json LibraryTools::toolSpecs()
{
    json specs = json::array();

    specs.push_back({
        {"name", "get_library_overview"},
        {"description",
         "Summarizes the library: total track count, how many tracks have artist, genre and year tags, "
         "the year range, every genre with its track count (most common first), and an alphabetical list "
         "of artists (truncated to 300). Takes no arguments and returns no tracks."},
        {"input_schema", {
            {"type", "object"},
            {"properties", json::object()},
            {"additionalProperties", false}}}});

    specs.push_back(textSearchSpec(
        "search_by_artist", "artist_name",
        "Finds tracks whose artist tag contains the query (case-insensitive substring match, so "
        "\"beatles\" matches \"The Beatles\"). Tracks without an artist tag never match.",
        "Artist or band name, or part of it."));

    specs.push_back(textSearchSpec(
        "search_by_genre", "genre",
        "Finds tracks whose genre tag contains the query (case-insensitive substring match, so "
        "\"rock\" also matches \"Indie Rock\"). Genre tags vary between libraries and many tracks "
        "lack one, so a genre search alone can miss fitting tracks.",
        "Genre name or part of it, e.g. \"jazz\" or \"hip hop\"."));

    specs.push_back(textSearchSpec(
        "search_by_album", "album_name",
        "Finds tracks whose album tag contains the query (case-insensitive substring match).",
        "Album name or part of it."));

    specs.push_back(textSearchSpec(
        "search_by_title", "title",
        "Finds tracks whose title contains the query (case-insensitive substring match). Untagged "
        "tracks are matched on their filename.",
        "Song title or a word from it."));

    specs.push_back({
        {"name", "search_by_year_range"},
        {"description",
         std::string("Finds tracks whose year tag falls within the range, inclusive. Tracks without a "
                     "year tag never match.") + RESULT_FORMAT},
        {"input_schema", {
            {"type", "object"},
            {"properties", {
                {"start_year", {{"type", "integer"}, {"description", "First year of the range, inclusive."}}},
                {"end_year", {{"type", "integer"}, {"description", "Last year of the range, inclusive."}}},
                {"max_results", maxResultsSchema()}}},
            {"required", json::array({"start_year", "end_year"})},
            {"additionalProperties", false}}}});

    return specs;
}

json LibraryTools::execute(const std::string &tool_name,
                           const json &input,
                           const LibrarySearch &search)
{
    spdlog::debug("Executing tool: {} with input: {}", tool_name, input.dump());

    try
    {
        if (tool_name == "get_library_overview")
        {
            return overview(search);
        }
        if (tool_name == "search_by_artist")
        {
            return resultJson(search.searchByArtist(requiredString(input, "artist_name"), maxResults(input)), search);
        }
        if (tool_name == "search_by_genre")
        {
            return resultJson(search.searchByGenre(requiredString(input, "genre"), maxResults(input)), search);
        }
        if (tool_name == "search_by_album")
        {
            return resultJson(search.searchByAlbum(requiredString(input, "album_name"), maxResults(input)), search);
        }
        if (tool_name == "search_by_title")
        {
            return resultJson(search.searchByTitle(requiredString(input, "title"), maxResults(input)), search);
        }
        if (tool_name == "search_by_year_range")
        {
            return resultJson(search.searchByYearRange(requiredYear(input, "start_year"),
                                                       requiredYear(input, "end_year"),
                                                       maxResults(input)),
                              search);
        }
    }
    catch (const std::exception &e)
    {
        return {{"error", std::string("Invalid arguments for ") + tool_name + ": " + e.what()}};
    }

    return {{"error", "Unknown tool: " + tool_name}};
}
