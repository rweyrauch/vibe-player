/*
 * vibe-player
 * tests/unit/test_library_tools.cpp
 *
 * LibraryTools: running the library searches with arguments a model sent.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "library_tools.h"

#include <gtest/gtest.h>

using nlohmann::json;

namespace
{
std::vector<TrackMetadata> MakeLibrary(int count)
{
    std::vector<TrackMetadata> lib;
    for (int i = 0; i < count; ++i)
    {
        TrackMetadata t;
        t.filepath = "/lib/" + std::to_string(i) + ".mp3";
        t.filename = std::to_string(i) + ".mp3";
        t.title = "Song " + std::to_string(i);
        t.artist = "Band";
        t.year = 1950 + i % 50;
        t.duration_ms = 1000;
        t.file_mtime = 0;
        lib.push_back(t);
    }
    return lib;
}

const LibrarySearch &Search()
{
    static const std::vector<TrackMetadata> lib = MakeLibrary(300);
    static const LibrarySearch search(lib);
    return search;
}

size_t Returned(const json &result)
{
    EXPECT_FALSE(result.contains("error")) << result.dump();
    return result.value("tracks", json::array()).size();
}
} // namespace

TEST(LibraryTools, MaxResultsIsClampedWhateverTheModelSends)
{
    auto run = [](const json &max)
    { return Returned(LibraryTools::execute("search_by_artist", {{"artist_name", "Band"}, {"max_results", max}}, Search())); };

    EXPECT_EQ(run(10), 10u);
    EXPECT_EQ(run(2.9), 2u);
    EXPECT_EQ(run(0), 1u);
    EXPECT_EQ(run(-5), 1u);
    EXPECT_EQ(run(-1e300), 1u);
    EXPECT_EQ(run(1e30), 200u);
    EXPECT_EQ(run(json(UINT64_MAX)), 200u);
    EXPECT_EQ(run(json(INT64_MIN)), 1u);
    EXPECT_EQ(run("many"), 50u); // not a number: the default
}

TEST(LibraryTools, HugeYearsSearchTheWholeRange)
{
    const json all = LibraryTools::execute("search_by_year_range",
                                           {{"start_year", -1e300}, {"end_year", 1e300}, {"max_results", 200}},
                                           Search());
    EXPECT_EQ(all.value("total_matches", 0), 300);

    const json some = LibraryTools::execute("search_by_year_range",
                                            {{"start_year", 1990.5}, {"end_year", json(UINT64_MAX)}},
                                            Search());
    EXPECT_EQ(some.value("total_matches", 0), 60); // 1990-1999, six tracks each
}

TEST(LibraryTools, BadArgumentsAreErrorsNotExceptions)
{
    EXPECT_TRUE(LibraryTools::execute("search_by_year_range", {{"start_year", "1990"}, {"end_year", 2000}}, Search())
                    .contains("error"));
    EXPECT_TRUE(LibraryTools::execute("search_by_artist", json::array(), Search()).contains("error"));
    EXPECT_TRUE(LibraryTools::execute("search_by_artist", nullptr, Search()).contains("error"));
    EXPECT_TRUE(LibraryTools::execute("no_such_tool", json::object(), Search()).contains("error"));
}
