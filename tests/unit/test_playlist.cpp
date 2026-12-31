/*
 * vibe-player
 * tests/unit/test_playlist.cpp
 *
 * Playlist: reading text and M3U playlists, navigation, and writing.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "make_test_media.h"
#include "playlist.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace
{
TrackMetadata Track(const std::string &path, std::optional<std::string> title = std::nullopt,
                    std::optional<std::string> artist = std::nullopt, int64_t duration_ms = 0)
{
    TrackMetadata t;
    t.filepath = path;
    t.filename = fs::path(path).filename().string();
    t.title = std::move(title);
    t.artist = std::move(artist);
    t.duration_ms = duration_ms;
    t.file_mtime = 0;
    return t;
}
} // namespace

TEST(PlaylistFromText, ReadsOnePathPerLine)
{
    auto p = Playlist::fromText("/music/a.mp3\n/music/b.flac\n", "", "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->paths(), (std::vector<std::string>{"/music/a.mp3", "/music/b.flac"}));
    EXPECT_EQ(p->size(), 2u);
}

TEST(PlaylistFromText, SkipsBlankLinesAndCommentsAndTrims)
{
    auto p = Playlist::fromText("#EXTM3U\n\n  /a.mp3  \r\n#EXTINF:12,Artist - Title\n\t/b.mp3\n   \n# note\n", "",
                                "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->paths(), (std::vector<std::string>{"/a.mp3", "/b.mp3"}));
}

TEST(PlaylistFromText, SkipsAByteOrderMark)
{
    auto p = Playlist::fromText("\xEF\xBB\xBF#EXTM3U\r\n/music/a.mp3\r\n", "", "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->paths(), (std::vector<std::string>{"/music/a.mp3"}));
    p = Playlist::fromText("\xEF\xBB\xBF/music/a.mp3\n", "", "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->paths(), (std::vector<std::string>{"/music/a.mp3"}));
}

TEST(PlaylistFromText, LastLineWithoutNewline)
{
    auto p = Playlist::fromText("/a.mp3\n/b.mp3", "", "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->size(), 2u);
}

TEST(PlaylistFromText, RejectsEmptyPlaylists)
{
    EXPECT_FALSE(Playlist::fromText("", "", "test"));
    EXPECT_FALSE(Playlist::fromText("\n\n   \n", "", "test"));
    EXPECT_FALSE(Playlist::fromText("#EXTM3U\n# only comments\n", "", "test"));
}

TEST(PlaylistFromText, RejectsBinaryData)
{
    EXPECT_FALSE(Playlist::fromText(std::string("RIFF\0\0\0\0WAVE", 12), "", "test"));
}

TEST(PlaylistFromText, SkipsLinesTooLongToBePaths)
{
    const std::string huge(5000, 'x');
    auto p = Playlist::fromText(huge + "\n/ok.mp3\n", "", "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->paths(), (std::vector<std::string>{"/ok.mp3"}));
}

TEST(PlaylistFromFile, ResolvesRelativePathsAgainstThePlaylistFolder)
{
    TempDir dir;
    fs::create_directories(dir.file("music"));
    ASSERT_TRUE(WriteTestWav(dir.file("music/song.wav"), 100));
    WriteFile(dir.file("lists/p.txt"), "../music/song.wav\n");

    auto p = Playlist::fromFile(dir.file("lists/p.txt"));
    ASSERT_TRUE(p);
    p->extractAllMetadata();
    ASSERT_EQ(p->tracks().size(), 1u);
    EXPECT_EQ(p->tracks()[0].filepath, fs::canonical(dir.file("music/song.wav")).string());
    EXPECT_GT(p->tracks()[0].duration_ms, 0);
}

TEST(PlaylistFromFile, GivesTheFilesItNames)
{
    TempDir dir;
    WriteFile(dir.file("music/song.wav"), "x");
    fs::create_symlink(dir.file("music"), dir.file("link"));
    WriteFile(dir.file("p.txt"), "link/song.wav\n/no/such/file.mp3\n");
    const auto p = Playlist::fromFile(dir.file("p.txt"));
    ASSERT_TRUE(p);
    EXPECT_EQ(p->resolvedPaths(),
              (std::vector<std::string>{fs::canonical(dir.file("music/song.wav")).string(), "/no/such/file.mp3"}));

    TrackMetadata track;
    track.filepath = "/no/such/file.mp3";
    EXPECT_EQ(Playlist::fromTracks({track}).resolvedPaths(), (std::vector<std::string>{"/no/such/file.mp3"}));
}

TEST(PlaylistFromFile, ExpandsHomeDirectory)
{
    TempDir dir;
    ASSERT_TRUE(WriteTestWav(dir.file("song.wav"), 100));
    ScopedEnv home("HOME", dir.path().string());
    auto p = Playlist::fromText("~/song.wav\n", "", "test");
    ASSERT_TRUE(p);
    p->extractAllMetadata();
    EXPECT_EQ(p->tracks()[0].filepath, fs::canonical(dir.file("song.wav")).string());
}

TEST(PlaylistFromFile, KeepsMissingFilesSoThePlayerCanSkipThem)
{
    auto p = Playlist::fromText("/no/such/file.mp3\n", "", "test");
    ASSERT_TRUE(p);
    p->extractAllMetadata();
    ASSERT_EQ(p->tracks().size(), 1u);
    EXPECT_EQ(p->tracks()[0].filepath, "/no/such/file.mp3");
    EXPECT_EQ(p->tracks()[0].title, "file");
    EXPECT_EQ(p->tracks()[0].duration_ms, 0);
}

TEST(PlaylistFromFile, RejectsMissingFilesFoldersAndAudioFiles)
{
    TempDir dir;
    EXPECT_FALSE(Playlist::fromFile(dir.file("missing.m3u")));
    EXPECT_FALSE(Playlist::fromFile(dir.path().string()));
    ASSERT_TRUE(WriteTestWav(dir.file("song.wav"), 100));
    EXPECT_FALSE(Playlist::fromFile(dir.file("song.wav")));
}

TEST(PlaylistNavigation, MovesWithinBounds)
{
    Playlist p = Playlist::fromTracks({Track("/a"), Track("/b"), Track("/c")});
    EXPECT_EQ(p.currentIndex(), 0u);
    EXPECT_FALSE(p.hasPrevious());
    EXPECT_TRUE(p.hasNext());
    EXPECT_FALSE(p.previous());

    EXPECT_TRUE(p.advance());
    EXPECT_TRUE(p.advance());
    EXPECT_EQ(p.currentIndex(), 2u);
    EXPECT_FALSE(p.hasNext());
    EXPECT_FALSE(p.advance());
    EXPECT_EQ(p.currentIndex(), 2u);
    EXPECT_EQ(p.currentPath(), "/c");

    EXPECT_TRUE(p.previous());
    EXPECT_EQ(p.current().filepath, "/b");

    p.setIndex(7); // out of range: ignored
    EXPECT_EQ(p.currentIndex(), 1u);
    p.setIndex(0);
    EXPECT_EQ(p.currentIndex(), 0u);
    p.setIndex(2);
    p.reset();
    EXPECT_EQ(p.currentIndex(), 0u);
}

TEST(PlaylistNavigation, EmptyPlaylistHasNoNextTrack)
{
    Playlist p = Playlist::fromTracks({});
    EXPECT_TRUE(p.empty());
    EXPECT_EQ(p.size(), 0u);
    EXPECT_FALSE(p.hasNext());
    EXPECT_FALSE(p.advance());
    EXPECT_EQ(p.currentIndex(), 0u);
    EXPECT_EQ(p.currentPath(), "");
}

TEST(PlaylistNavigation, SingleTrack)
{
    Playlist p = Playlist::fromTracks({Track("/only")});
    EXPECT_FALSE(p.hasNext());
    EXPECT_FALSE(p.hasPrevious());
    EXPECT_FALSE(p.advance());
}

// Every track from the current one on, in play order
static std::vector<size_t> PlayOrder(Playlist p)
{
    std::vector<size_t> order{p.currentIndex()};
    while (p.advance())
        order.push_back(p.currentIndex());
    return order;
}

static Playlist TwentyTracks()
{
    std::vector<TrackMetadata> tracks;
    tracks.reserve(20);
    for (int i = 0; i < 20; ++i)
        tracks.push_back(Track("/m/" + std::to_string(i) + ".mp3"));
    return Playlist::fromTracks(tracks);
}

TEST(PlaylistShuffle, PlaysEveryOtherTrackOnceAfterTheCurrentOne)
{
    Playlist p = TwentyTracks();
    p.setIndex(5);
    p.setShuffle(true);
    EXPECT_TRUE(p.shuffled());
    EXPECT_EQ(p.currentIndex(), 5U);
    EXPECT_FALSE(p.hasPrevious());

    std::vector<size_t> order = PlayOrder(p);
    EXPECT_EQ(order.front(), 5U);
    EXPECT_FALSE(std::ranges::is_sorted(order.begin() + 1, order.end())); // 1 in 19! that it is
    std::ranges::sort(order);
    ASSERT_EQ(order.size(), 20U);
    for (size_t i = 0; i < order.size(); ++i)
        EXPECT_EQ(order[i], i);
    EXPECT_EQ(p.tracks()[3].filepath, "/m/3.mp3"); // the playlist itself is unchanged
}

TEST(PlaylistShuffle, NextAndPreviousRetraceTheSameOrder)
{
    Playlist p = TwentyTracks();
    p.setShuffle(true);
    const size_t second = p.nextIndex().value();
    ASSERT_TRUE(p.advance());
    EXPECT_EQ(p.currentIndex(), second);
    EXPECT_EQ(p.previousIndex(), 0U);
    ASSERT_TRUE(p.previous());
    EXPECT_EQ(p.nextIndex(), second);
}

TEST(PlaylistShuffle, TurningItOffGoesOnInThePlaylistsOrder)
{
    Playlist p = TwentyTracks();
    p.setShuffle(true);
    p.setIndex(7);
    p.setShuffle(false);
    EXPECT_FALSE(p.shuffled());
    EXPECT_EQ(p.currentIndex(), 7U);
    EXPECT_EQ(p.nextIndex(), 8U);
    EXPECT_EQ(p.previousIndex(), 6U);
}

TEST(PlaylistShuffle, BringingATrackForwardLosesNoOthers)
{
    Playlist p = TwentyTracks();
    p.setShuffle(true);
    for (int i = 0; i < 4; ++i)
        p.advance();
    const size_t current = p.currentIndex();
    const std::vector<size_t> to_come = PlayOrder(p);

    p.bringForward(to_come.back()); // still to come: moves up
    EXPECT_EQ(p.currentIndex(), current);
    EXPECT_EQ(p.nextIndex(), to_come.back());
    EXPECT_EQ(PlayOrder(p).size(), to_come.size());

    p.bringForward(p.firstIndex()); // already played: plays again
    EXPECT_EQ(p.currentIndex(), current);
    EXPECT_EQ(p.nextIndex(), 0U);
    EXPECT_EQ(PlayOrder(p).size(), to_come.size() + 1);

    p.bringForward(current); // nothing to do
    EXPECT_EQ(p.currentIndex(), current);
}

TEST(PlaylistShuffle, OneTrack)
{
    Playlist p = Playlist::fromTracks({Track("/m/a.mp3")});
    p.setShuffle(true);
    EXPECT_FALSE(p.nextIndex());
    EXPECT_FALSE(p.previousIndex());
    p.bringForward(0);
    EXPECT_EQ(p.currentIndex(), 0U);
}

TEST(PlaylistWrite, TextHasOnePathPerLine)
{
    Playlist p = Playlist::fromTracks({Track("/m/a.mp3"), Track("/m/b c.flac")});
    EXPECT_EQ(p.toText(), "/m/a.mp3\n/m/b c.flac\n");
}

TEST(PlaylistWrite, M3uHasDurationAndDisplayName)
{
    Playlist p = Playlist::fromTracks({Track("/m/a.mp3", "Song", "Band", 245900), Track("/m/b.mp3", "Solo"),
                                       Track("/m/c.mp3")});
    EXPECT_EQ(p.toM3u(), "#EXTM3U\n"
                         "#EXTINF:245,Band - Song\n/m/a.mp3\n"
                         "#EXTINF:0,Solo\n/m/b.mp3\n"
                         "#EXTINF:0,c.mp3\n/m/c.mp3\n");
}

TEST(PlaylistWrite, M3uFromPathsOnlyHasUnknownDurations)
{
    auto p = Playlist::fromText("/x/a.mp3\n", "", "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->toM3u(), "#EXTM3U\n#EXTINF:-1,\n/x/a.mp3\n");
}

TEST(PlaylistWrite, LeavesOutPathsThatWouldBreakTheFormat)
{
    // A file name can contain a line break; written as is it would split into
    // two lines, the second read back as a different path
    Playlist p = Playlist::fromTracks({Track("/m/good.mp3"), Track("/m/bad\n/etc/passwd"), Track("/m/cr\r.mp3")});
    EXPECT_EQ(p.toText(), "/m/good.mp3\n");
    EXPECT_EQ(p.toM3u(), "#EXTM3U\n#EXTINF:0,good.mp3\n/m/good.mp3\n");
}

TEST(PlaylistWrite, M3uDisplayNameIsOneLine)
{
    Playlist p = Playlist::fromTracks({Track("/m/a.mp3", "Two\nLines", "Band\r")});
    EXPECT_EQ(p.toM3u(), "#EXTM3U\n#EXTINF:0,Band  - Two Lines\n/m/a.mp3\n");
}

TEST(PlaylistWrite, SaveToFileWritesTheChosenFormat)
{
    TempDir dir;
    Playlist p = Playlist::fromTracks({Track("/m/a.mp3", "Song", "Band", 1000)});
    ASSERT_TRUE(p.saveToFile(dir.file("p.txt"), PlaylistFormat::TEXT));
    EXPECT_EQ(ReadFile(dir.file("p.txt")), "/m/a.mp3\n");
    ASSERT_TRUE(p.saveToFile(dir.file("p.m3u"), PlaylistFormat::M3U));
    EXPECT_EQ(ReadFile(dir.file("p.m3u")), "#EXTM3U\n#EXTINF:1,Band - Song\n/m/a.mp3\n");
}

TEST(PlaylistWrite, WritesPathsRelativeToAFolder)
{
    const Playlist p = Playlist::fromTracks({Track("/m/pop/a.mp3"), Track("/m/b c.mp3"), Track("/x/d.mp3"),
                                             Track("/m/pop/#1 hits/e.mp3"), Track("/m/pop/~/f.mp3"),
                                             Track("/m/pop/ g.mp3"), Track("/m/pop/..h/i.mp3")});
    const std::string expected = "a.mp3\n../b c.mp3\n../../x/d.mp3\n./#1 hits/e.mp3\n./~/f.mp3\n./ g.mp3\n..h/i.mp3\n";
    EXPECT_EQ(p.toText("/m/pop"), expected);
    EXPECT_EQ(p.toText("/m/pop/"), expected);
    EXPECT_EQ(Playlist::fromTracks({Track("/m/a.mp3")}).toM3u("/m"), "#EXTM3U\n#EXTINF:0,a.mp3\na.mp3\n");
}

TEST(PlaylistWrite, RelativePathsLeadBackToTheTracks)
{
    const TempDir dir;
    const std::vector<std::string> files = {dir.file("music/#1.mp3"), dir.file("music/bj\xF6rk/a.mp3"),
                                            dir.file("disk/lists/b.mp3")};
    for (const std::string &file : files)
        WriteFile(file, "x");
    // ".." in a linked folder leads to the disk, not back to where the link is
    fs::create_directory_symlink(dir.file("disk/lists"), dir.file("lists"));
    fs::create_directory_symlink(dir.file("music"), dir.file("disk/lists/linked"));

    Playlist p = Playlist::fromTracks({Track(files[0]), Track(files[1]), Track(files[2]),
                                       Track(dir.file("lists/linked/#1.mp3"))});
    std::vector<std::string> real;
    for (const std::string &file : {files[0], files[1], files[2], files[0]})
        real.push_back(fs::canonical(file).string());
    for (const char *name : {"lists/p.m3u", "disk/lists/p.txt", "p.txt", "music/p.txt", "lists/../p.txt"})
    {
        ASSERT_TRUE(p.saveToFile(dir.file(name), PlaylistFormat::TEXT, true));
        const std::string text = ReadFile(dir.file(name));
        EXPECT_EQ(text.find(dir.path().filename().string()), std::string::npos) << name << "\n" << text;
        const auto read = Playlist::fromFile(dir.file(name));
        ASSERT_TRUE(read) << name;
        EXPECT_EQ(read->resolvedPaths(), real) << name << "\n" << text;
    }
    ASSERT_TRUE(p.saveToFile(dir.file("lists/p.txt"), PlaylistFormat::TEXT, true));
    EXPECT_TRUE(ReadFile(dir.file("lists/p.txt")).ends_with("\nlinked/#1.mp3\n")); // As the track was given
}

TEST(PlaylistWrite, SaveToFileReportsErrors)
{
    TempDir dir;
    Playlist p = Playlist::fromTracks({Track("/m/a.mp3")});
    EXPECT_FALSE(p.saveToFile(dir.file("no/such/folder/p.txt")));
    if (fs::exists("/dev/full"))
    {
        // Opens fine, but every write fails (no space left on device)
        EXPECT_FALSE(p.saveToFile("/dev/full"));
    }
}

TEST(PlaylistComments, M3uSaysHowItWasMade)
{
    std::vector<TrackMetadata> tracks = {Track("/m/a.mp3"), Track("/m/b.mp3"), Track("/m/c.mp3")};
    tracks[0].reason = "Slow drums\n/etc/passwd";
    tracks[2].reason = "\n"; // Nothing to say
    Playlist p = Playlist::fromTracks(tracks);
    p.setPrompts({"rainy\nSunday", "", "\x1b[2Jslower"});
    EXPECT_EQ(p.toM3u(), "#EXTM3U\n"
                         "# Prompt: rainy Sunday\n"
                         "# Prompt: [2Jslower\n"
                         "# Reason: Slow drums /etc/passwd\n"
                         "#EXTINF:0,a.mp3\n/m/a.mp3\n"
                         "#EXTINF:0,b.mp3\n/m/b.mp3\n"
                         "#EXTINF:0,c.mp3\n/m/c.mp3\n");
    EXPECT_EQ(p.toText(), "/m/a.mp3\n/m/b.mp3\n/m/c.mp3\n");
}

TEST(PlaylistComments, AreReadBack)
{
    using Strings = std::vector<std::string>;
    const auto p = Playlist::fromText("#EXTM3U\r\n# Prompt: jazz\r\n# Prompt: slower\r\n# Something else\r\n"
                                      "# Reason: Calm\r\n#EXTINF:1,A\r\n/a.mp3\r\n"
                                      "/b.mp3\n# Reason: Not for c\n" +
                                          std::string(5000, 'x') + "\n/c.mp3\n# Reason: \x1b[2JQuiet \xff\n/d.mp3\n# Prompt: " +
                                          std::string(20000, 'x') + "\n",
                                      "", "test");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->prompts(), (Strings{"jazz", "slower"}));
    EXPECT_EQ(p->paths(), (Strings{"/a.mp3", "/b.mp3", "/c.mp3", "/d.mp3"}));
    EXPECT_EQ(p->reasons(), (Strings{"Calm", "", "", "[2JQuiet "}));
}

TEST(PlaylistEdit, PrependsAndRemoves)
{
    auto p = Playlist::fromText("# Reason: A\n/a.mp3\n/b.mp3\n# Reason: C\n/c.mp3\n", "", "test");
    ASSERT_TRUE(p);
    p->extractAllMetadata();
    p->setIndex(1);
    p->prepend(Track("/x.mp3"));
    EXPECT_EQ(p->currentIndex(), 0u);
    EXPECT_EQ(p->currentPath(), "/x.mp3");
    ASSERT_EQ(p->size(), 4u);
    EXPECT_EQ(p->tracks()[1].reason, "A");
    EXPECT_EQ(p->reasons()[3], "C");

    p->setIndex(2);
    p->remove(0); // before the current one
    EXPECT_EQ(p->current().filepath, "/b.mp3");
    EXPECT_EQ(p->currentIndex(), 1u);
    p->remove(2); // after it
    EXPECT_EQ(p->current().filepath, "/b.mp3");
    p->remove(1); // that one, the last
    EXPECT_EQ(p->current().filepath, "/a.mp3");
    p->remove(5);
    EXPECT_EQ(p->toText(), "/a.mp3\n");
    p->remove(0);
    EXPECT_TRUE(p->empty());
    EXPECT_EQ(p->currentIndex(), 0u);
}

TEST(PlaylistEdit, RemovesFromAShuffledPlaylist)
{
    Playlist p = Playlist::fromTracks({Track("/a"), Track("/b"), Track("/c"), Track("/d")});
    p.setPlayOrder({2, 0, 3, 1});
    p.setIndex(3);
    p.remove(0);
    EXPECT_EQ(p.playOrder(), (std::vector<size_t>{1, 2, 0}));
    EXPECT_EQ(p.current().filepath, "/d");
    ASSERT_TRUE(p.advance());
    EXPECT_EQ(p.current().filepath, "/b");
}
