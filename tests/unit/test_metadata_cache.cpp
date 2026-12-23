/*
 * vibe-player
 * tests/unit/test_metadata_cache.cpp
 *
 * MetadataCache: the per-library JSON cache of track tags.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "metadata_cache.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <unistd.h>

namespace fs = std::filesystem;

namespace
{
std::vector<TrackMetadata> SampleTracks()
{
    TrackMetadata a;
    a.filepath = "/lib/a.mp3";
    a.filename = "a.mp3";
    a.title = "Alpha";
    a.artist = "Band";
    a.year = 1999;
    a.duration_ms = 1000;
    a.file_mtime = 11;
    TrackMetadata b;
    b.filepath = "/lib/caf\xE9.mp3"; // not UTF-8
    b.filename = "caf.mp3";
    b.duration_ms = 2000;
    b.file_mtime = 22;
    return {a, b};
}

size_t CountCacheFiles(const fs::path &dir)
{
    size_t n = 0;
    for (const auto &e : fs::directory_iterator(dir))
        n += e.path().extension() == ".json";
    return n;
}
} // namespace

TEST(NormalizeLibraryPath, SpellingsOfOnePathAreEqual)
{
    TempDir dir;
    const std::string abs = (dir.path() / "Music").string();
    fs::create_directories(abs);
    const auto old_cwd = fs::current_path();
    fs::current_path(dir.path());
    EXPECT_EQ(MetadataCache::normalizeLibraryPath("Music"), abs);
    EXPECT_EQ(MetadataCache::normalizeLibraryPath("Music/"), abs);
    EXPECT_EQ(MetadataCache::normalizeLibraryPath("./Music//"), abs);
    EXPECT_EQ(MetadataCache::normalizeLibraryPath("Music/../Music"), abs);
    EXPECT_EQ(MetadataCache::normalizeLibraryPath(abs + "/"), abs);
    fs::current_path(old_cwd);
    EXPECT_EQ(MetadataCache::normalizeLibraryPath("/"), "/");
}

TEST(MetadataCache, SavesAndLoadsTracks)
{
    TempDir dir;
    MetadataCache cache(dir.file("cache"));
    const auto tracks = SampleTracks();
    ASSERT_TRUE(cache.save("/lib", tracks));

    auto loaded = cache.load("/lib/");
    ASSERT_TRUE(loaded);
    ASSERT_EQ(loaded->size(), 2u);
    EXPECT_EQ((*loaded)[0].filepath, "/lib/a.mp3");
    EXPECT_EQ((*loaded)[0].title, "Alpha");
    EXPECT_EQ((*loaded)[0].year, 1999);
    EXPECT_EQ((*loaded)[1].filepath, "/lib/caf\xE9.mp3");
    EXPECT_EQ(CountCacheFiles(dir.file("cache")), 1u);
    for (const auto &e : fs::directory_iterator(dir.file("cache")))
        EXPECT_NE(e.path().extension(), ".tmp") << "temporary file left behind";
}

TEST(MetadataCache, EachLibraryHasItsOwnCache)
{
    TempDir dir;
    MetadataCache cache(dir.file("cache"));
    ASSERT_TRUE(cache.save("/lib1", SampleTracks()));
    EXPECT_FALSE(cache.load("/lib2"));
    ASSERT_TRUE(cache.save("/lib2", {}));
    EXPECT_EQ(CountCacheFiles(dir.file("cache")), 2u);
    auto empty = cache.load("/lib2");
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->empty());
}

TEST(MetadataCache, IgnoresDamagedOrOldCaches)
{
    TempDir dir;
    const std::string cache_dir = dir.file("cache");
    MetadataCache cache(cache_dir);
    ASSERT_TRUE(cache.save("/lib", SampleTracks()));
    std::string cache_file;
    for (const auto &e : fs::directory_iterator(cache_dir))
        cache_file = e.path().string();

    WriteFile(cache_file, "{ this is not json");
    EXPECT_FALSE(cache.load("/lib"));

    WriteFile(cache_file, R"({"version": 2, "library_path": "/lib", "tracks": []})");
    EXPECT_FALSE(cache.load("/lib"));

    WriteFile(cache_file, R"({"version": 3, "library_path": "/elsewhere", "tracks": []})");
    EXPECT_FALSE(cache.load("/lib"));

    WriteFile(cache_file, R"({"version": 3, "library_path": "/lib", "tracks": "not a list"})");
    auto odd = cache.load("/lib");
    EXPECT_TRUE(!odd || odd->empty());

    // Bad entries are dropped; good ones kept
    WriteFile(cache_file, R"({"version": 3, "library_path": "/lib", "tracks": [
        {"filepath": "/lib/ok.mp3", "filename": "ok.mp3", "duration_ms": 1, "file_mtime": 1},
        {"filename": "no-path.mp3"},
        42
    ]})");
    auto partial = cache.load("/lib");
    ASSERT_TRUE(partial);
    ASSERT_EQ(partial->size(), 1u);
    EXPECT_EQ((*partial)[0].filepath, "/lib/ok.mp3");
}

TEST(MetadataCache, ClearRemovesTheCache)
{
    TempDir dir;
    MetadataCache cache(dir.file("cache"));
    ASSERT_TRUE(cache.save("/lib", SampleTracks()));
    cache.clear("/lib");
    EXPECT_FALSE(cache.load("/lib"));
    EXPECT_EQ(CountCacheFiles(dir.file("cache")), 0u);
    cache.clear("/lib"); // nothing to clear: no error
}

TEST(MetadataCache, ReportsWhenItCannotSave)
{
    if (geteuid() == 0)
        GTEST_SKIP() << "root can write anywhere";
    TempDir dir;
    fs::create_directories(dir.file("cache"));
    MetadataCache cache(dir.file("cache"));
    fs::permissions(dir.file("cache"), fs::perms::owner_read | fs::perms::owner_exec);
    EXPECT_FALSE(cache.save("/lib", SampleTracks()));
    fs::permissions(dir.file("cache"), fs::perms::owner_all);
}
