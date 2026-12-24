/*
 * vibe-player
 * tests/unit/test_metadata.cpp
 *
 * MetadataExtractor (tags from audio files, folder scans) and TrackMetadata's
 * JSON form, used by the library cache.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "make_test_media.h"
#include "metadata.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;
using json = nlohmann::json;

TEST(MetadataExtract, ReadsTagsAndDuration)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("t.wav"), 1500,
                             {{"TITLE", "So What"},
                              {"ARTIST", "Miles Davis"},
                              {"ALBUM", "Kind of Blue"},
                              {"GENRE", "Jazz"},
                              {"DATE", "1959"}}));
    auto m = MetadataExtractor::extract(dir.file("t.wav"));
    ASSERT_TRUE(m);
    EXPECT_EQ(m->filepath, dir.file("t.wav"));
    EXPECT_EQ(m->filename, "t.wav");
    EXPECT_EQ(m->title, "So What");
    EXPECT_EQ(m->artist, "Miles Davis");
    EXPECT_EQ(m->album, "Kind of Blue");
    EXPECT_EQ(m->genre, "Jazz");
    EXPECT_EQ(m->year, 1959);
    EXPECT_NEAR(static_cast<double>(m->duration_ms), 1500.0, 50.0);
    EXPECT_GT(m->file_mtime, 0);
}

TEST(MetadataExtract, UsesTheFileNameWhenThereIsNoTitle)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("07 - Untitled.wav"), 200));
    auto m = MetadataExtractor::extract(dir.file("07 - Untitled.wav"));
    ASSERT_TRUE(m);
    EXPECT_EQ(m->title, "07 - Untitled");
    EXPECT_FALSE(m->artist);
    EXPECT_FALSE(m->year);
}

TEST(MetadataExtract, MakesTagsSafeToPrint)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("e.wav"), 200,
                             {{"TITLE", "Evil\x1B]0;owned\x07 Title"}, {"ARTIST", "Line\nBreak"}}));
    auto m = MetadataExtractor::extract(dir.file("e.wav"));
    ASSERT_TRUE(m);
    EXPECT_EQ(m->title, "Evil]0;owned Title");
    EXPECT_EQ(m->artist, "Line Break");
}

TEST(MetadataExtract, KeepsTheRealPathOfNonUtf8Names)
{
    TempDir dir;
    const std::string path = dir.file("caf\xE9.wav"); // Latin-1 é
    ASSERT_TRUE(WriteTestWav(path, 200));
    auto m = MetadataExtractor::extract(path);
    ASSERT_TRUE(m);
    EXPECT_EQ(m->filepath, path);    // the bytes on disk, so it can be opened
    EXPECT_EQ(m->filename, "caf.wav"); // the display form is valid UTF-8
}

TEST(MetadataExtract, RejectsMissingAndUnreadableFiles)
{
    TempDir dir;
    EXPECT_FALSE(MetadataExtractor::extract(dir.file("missing.mp3")));
    WriteFile(dir.file("garbage.mp3"), "this is not audio at all");
    EXPECT_FALSE(MetadataExtractor::extract(dir.file("garbage.mp3")));
    // Too long for the filesystem: an error to look up, not just missing
    EXPECT_FALSE(MetadataExtractor::extract(dir.file(std::string(5000, 'a') + ".mp3")));
}

TEST(MetadataScan, FindsAudioFilesRecursivelyAndSortsThem)
{
    TempDir dir;
    fs::create_directories(dir.file("b/deeper"));
    ASSERT_TRUE(WriteTestWav(dir.file("b/deeper/3.wav"), 100));
    ASSERT_TRUE(WriteTestWav(dir.file("a.wav"), 100));
    ASSERT_TRUE(WriteTestWav(dir.file("b/2.WAV"), 100)); // extensions match in any case
    WriteFile(dir.file("notes.txt"), "not audio");
    WriteFile(dir.file("cover.jpg"), "not audio");
    WriteFile(dir.file("broken.mp3"), "not audio either"); // right extension, unreadable

    auto all = MetadataExtractor::extractFromDirectory(dir.path().string());
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all[0].filepath, dir.file("a.wav"));
    EXPECT_EQ(all[1].filepath, dir.file("b/2.WAV"));
    EXPECT_EQ(all[2].filepath, dir.file("b/deeper/3.wav"));

    auto top = MetadataExtractor::extractFromDirectory(dir.path().string(), /*recursive=*/false);
    ASSERT_EQ(top.size(), 1u);
    EXPECT_EQ(top[0].filepath, dir.file("a.wav"));
}

TEST(MetadataScan, ReusesEntriesForUnchangedFiles)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("a.wav"), 100, {{"TITLE", "A"}}));
    ASSERT_TRUE(WriteTestWav(dir.file("b.wav"), 100, {{"TITLE", "B"}}));
    auto first = MetadataExtractor::extractFromDirectory(dir.path().string());
    ASSERT_EQ(first.size(), 2u);

    // Pretend the earlier scan saw different tags; unchanged files keep them
    first[0].title = "cached A";
    first[1].title = "cached B";

    // Change b.wav, making sure its modification time moves on
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ASSERT_TRUE(WriteTestWav(dir.file("b.wav"), 100, {{"TITLE", "B2"}}));
    ASSERT_TRUE(WriteTestWav(dir.file("c.wav"), 100, {{"TITLE", "C"}}));

    size_t reused = 99;
    auto second = MetadataExtractor::extractFromDirectory(dir.path().string(), true, false, &first, &reused);
    ASSERT_EQ(second.size(), 3u);
    EXPECT_EQ(reused, 1u);
    EXPECT_EQ(second[0].title, "cached A");
    EXPECT_EQ(second[1].title, "B2");
    EXPECT_EQ(second[2].title, "C");
}

TEST(MetadataScan, MissingFolderGivesNoTracks)
{
    TempDir dir;
    EXPECT_TRUE(MetadataExtractor::extractFromDirectory(dir.file("missing")).empty());
    ASSERT_TRUE(WriteTestWav(dir.file("a.wav"), 100));
    EXPECT_TRUE(MetadataExtractor::extractFromDirectory(dir.file("a.wav")).empty()); // a file, not a folder
}

TEST(MetadataScan, SkipsFoldersThatCannotBeRead)
{
    if (geteuid() == 0)
        GTEST_SKIP() << "root can read every folder";
    TempDir dir;
    fs::create_directories(dir.file("locked"));
    ASSERT_TRUE(WriteTestWav(dir.file("locked/hidden.wav"), 100));
    ASSERT_TRUE(WriteTestWav(dir.file("open.wav"), 100));
    fs::permissions(dir.file("locked"), fs::perms::none);
    auto all = MetadataExtractor::extractFromDirectory(dir.path().string());
    fs::permissions(dir.file("locked"), fs::perms::owner_all);
    ASSERT_EQ(all.size(), 1u);
    EXPECT_EQ(all[0].filepath, dir.file("open.wav"));
}

TEST(TrackMetadataJson, RoundTrips)
{
    TrackMetadata t;
    t.filepath = "/music/Bj\xC3\xB6rk/Joga.flac";
    t.filename = "Joga.flac";
    t.title = "J\xC3\xB3ga";
    t.artist = "Bj\xC3\xB6rk";
    t.album = "Homogenic";
    t.genre = std::nullopt;
    t.year = 1997;
    t.duration_ms = 305000;
    t.file_mtime = 1234567890123456789;

    auto back = TrackMetadata::fromJson(json::parse(t.toJson().dump()));
    ASSERT_TRUE(back);
    EXPECT_EQ(back->filepath, t.filepath);
    EXPECT_EQ(back->filename, t.filename);
    EXPECT_EQ(back->title, t.title);
    EXPECT_EQ(back->artist, t.artist);
    EXPECT_EQ(back->album, t.album);
    EXPECT_EQ(back->genre, t.genre);
    EXPECT_EQ(back->year, t.year);
    EXPECT_EQ(back->duration_ms, t.duration_ms);
    EXPECT_EQ(back->file_mtime, t.file_mtime);
}

TEST(TrackMetadataJson, KeepsNonUtf8PathsAsHex)
{
    TrackMetadata t;
    t.filepath = "/music/caf\xE9.mp3";
    t.filename = "caf.mp3";
    t.duration_ms = 1;
    t.file_mtime = 2;
    json j = t.toJson();
    EXPECT_EQ(j["filepath"], "/music/caf.mp3");
    EXPECT_EQ(j["filepath_hex"], "2f6d757369632f636166e92e6d7033");
    EXPECT_NO_THROW(j.dump());
    auto back = TrackMetadata::fromJson(j);
    ASSERT_TRUE(back);
    EXPECT_EQ(back->filepath, t.filepath);
}

TEST(TrackMetadataJson, PathsWithSurrogateBytesCanBeSaved)
{
    TrackMetadata t;
    t.filepath = "/music/odd\xED\xA0\x80name.mp3";
    t.filename = "oddname.mp3";
    t.duration_ms = 1;
    t.file_mtime = 2;
    json j = t.toJson();
    EXPECT_NO_THROW(j.dump());
    auto back = TrackMetadata::fromJson(json::parse(j.dump()));
    ASSERT_TRUE(back);
    EXPECT_EQ(back->filepath, t.filepath);
}

TEST(TrackMetadataJson, OptionalFieldsMayBeMissing)
{
    // Older or hand-edited caches may leave out the optional tags entirely
    json j = {{"filepath", "/a.mp3"}, {"filename", "a.mp3"}, {"duration_ms", 1000}, {"file_mtime", 5}};
    auto t = TrackMetadata::fromJson(j);
    ASSERT_TRUE(t);
    EXPECT_FALSE(t->title);
    EXPECT_FALSE(t->artist);
    EXPECT_FALSE(t->album);
    EXPECT_FALSE(t->genre);
    EXPECT_FALSE(t->year);
}

TEST(TrackMetadataJson, RejectsBadEntries)
{
    const json good = {{"filepath", "/a.mp3"}, {"filename", "a.mp3"}, {"title", "T"}, {"artist", nullptr},
                       {"album", nullptr},     {"genre", nullptr},     {"year", 2001}, {"duration_ms", 1000},
                       {"file_mtime", 5}};
    ASSERT_TRUE(TrackMetadata::fromJson(good));

    for (const char *required : {"filepath", "filename", "duration_ms", "file_mtime"})
    {
        json j = good;
        j.erase(required);
        EXPECT_FALSE(TrackMetadata::fromJson(j)) << "without " << required;
    }

    json wrong_type = good;
    wrong_type["title"] = 42;
    EXPECT_FALSE(TrackMetadata::fromJson(wrong_type));

    json year_text = good;
    year_text["year"] = "2001";
    EXPECT_FALSE(TrackMetadata::fromJson(year_text));

    json bad_hex = good;
    bad_hex["filepath_hex"] = "zz";
    EXPECT_FALSE(TrackMetadata::fromJson(bad_hex));

    EXPECT_FALSE(TrackMetadata::fromJson(json::array({1, 2})));
    EXPECT_FALSE(TrackMetadata::fromJson(json("a string")));
}

TEST(TrackMetadataJson, CleansTextFromTheCache)
{
    json j = {{"filepath", "/a.mp3"}, {"filename", "a\x1B.mp3"}, {"title", "T\x1B[2J"}, {"artist", nullptr},
              {"album", nullptr},     {"genre", nullptr},         {"year", nullptr},      {"duration_ms", 1},
              {"file_mtime", 1}};
    auto t = TrackMetadata::fromJson(j);
    ASSERT_TRUE(t);
    EXPECT_EQ(t->filename, "a.mp3");
    EXPECT_EQ(t->title, "T[2J");
}
