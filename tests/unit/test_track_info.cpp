/*
 * vibe-player
 * tests/unit/test_track_info.cpp
 *
 * The details shown in tui-player's song info pop-up.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "make_test_media.h"
#include "test_support.h"
#include "track_info.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <map>

namespace
{
using Tags = std::map<std::string, std::string>;

class TrackInfoTest : public ::testing::Test
{
protected:
    // The info for a one-second track with the given tags, by label
    Tags Info(const Tags &tags, const std::string &name = "song.wav")
    {
        const std::string path = dir_.file(name);
        EXPECT_TRUE(WriteTestWav(path, 1000, tags));
        const auto track = MetadataExtractor::extract(path);
        EXPECT_TRUE(track);
        Tags by_label;
        if (track)
        {
            for (const auto &entry : LoadTrackInfo(*track))
                by_label[entry.label] = entry.value;
        }
        return by_label;
    }

    TempDir dir_;
};
} // namespace

TEST_F(TrackInfoTest, UntaggedFilesShowOnlyTheFile)
{
    const Tags info = Info({}, "A song, with a name.wav");
    EXPECT_EQ(info.size(), 4u);
    EXPECT_EQ(info.at("File"), "A song, with a name.wav");
    EXPECT_EQ(info.at("Folder"),
              std::filesystem::path(dir_.file("x")).lexically_normal().parent_path().string());
    EXPECT_EQ(info.at("Format"), "WAV, 16-bit, 8 kHz, mono, 128 kbps");
    EXPECT_EQ(info.at("Size"), "16 kB");
}

TEST_F(TrackInfoTest, ShowsTheTags)
{
    const Tags info = Info({{"ARTIST", "A"},
                            {"ALBUMARTIST", "Various"},
                            {"TRACKNUMBER", "05/17"},
                            {"DISCNUMBER", "1/2"},
                            {"DATE", "1995-03-14"},
                            {"ORIGINALDATE", "1987"},
                            {"GENRE", "New Wave"},
                            {"COMPOSER", "B"}});
    EXPECT_EQ(info.at("Album artist"), "Various");
    EXPECT_EQ(info.at("Album track"), "5 of 17, disc 1 of 2");
    EXPECT_EQ(info.at("Released"), "1995 (first released 1987)");
    EXPECT_EQ(info.at("Genre"), "New Wave");
    EXPECT_EQ(info.at("Composer"), "B");
}

TEST_F(TrackInfoTest, LeavesOutWhatSaysNothingNew)
{
    const Tags info = Info({{"ARTIST", "A"},
                            {"ALBUMARTIST", "A"},
                            {"TRACKNUMBER", "5"},
                            {"DISCNUMBER", "1/1"},
                            {"DATE", "1995"},
                            {"ORIGINALDATE", "1995-01-01"}});
    EXPECT_EQ(info.count("Album artist"), 0u);
    EXPECT_EQ(info.at("Album track"), "5");
    EXPECT_EQ(info.at("Released"), "1995");
}

TEST_F(TrackInfoTest, ToleratesOddNumbers)
{
    const Tags info = Info({{"TRACKNUMBER", "99999999999999999999/x"}, {"DATE", "soon"}});
    EXPECT_EQ(info.at("Album track"), "999999");
    EXPECT_EQ(info.count("Released"), 0u);
    EXPECT_EQ(Info({{"TRACKNUMBER", "A1"}}).count("Album track"), 0u);
}

TEST_F(TrackInfoTest, IsSafeToPrint)
{
    const Tags info = Info({{"COMPOSER", "x\x1b[2Jy"}}, "bad\x1bname\xff.wav");
    for (const auto &[label, value] : info)
        EXPECT_EQ(value.find('\x1b'), std::string::npos) << label;
    EXPECT_EQ(info.at("File"), "badname.wav");
}

TEST_F(TrackInfoTest, MissingFilesStillShowTheirName)
{
    TrackMetadata track;
    track.filepath = dir_.file("gone.mp3");
    const auto info = LoadTrackInfo(track);
    ASSERT_EQ(info.size(), 2u);
    EXPECT_EQ(info[0].value, "gone.mp3");
    EXPECT_EQ(info[1].label, "Folder");
}

TEST(WrapWhole, BreaksAtSpacesAndSlashes)
{
    using Lines = std::vector<std::string>;
    EXPECT_EQ(WrapWhole("", 10), Lines{""});
    EXPECT_EQ(WrapWhole("short", 10), Lines{"short"});
    EXPECT_EQ(WrapWhole("exactly 10", 10), Lines{"exactly 10"});
    EXPECT_EQ(WrapWhole("one two three", 7), (Lines{"one two", "three"}));
    EXPECT_EQ(WrapWhole("/home/me/Music", 9), (Lines{"/home/me/", "Music"}));
}

TEST(WrapWhole, KeepsEveryCharacterOfLongWords)
{
    const auto lines = WrapWhole("a_very_long_file_name.flac", 6);
    std::string joined;
    for (const auto &line : lines)
    {
        EXPECT_LE(line.size(), 6u);
        joined += line;
    }
    EXPECT_EQ(joined, "a_very_long_file_name.flac");
}

TEST(WrapWhole, CountsColumnsAndNeverSplitsACharacter)
{
    using Lines = std::vector<std::string>;
    EXPECT_EQ(WrapWhole("日本語", 4), (Lines{"日本", "語"}));
    EXPECT_EQ(WrapWhole("日本", 1), (Lines{"日", "本"})); // too narrow: still ends
    EXPECT_EQ(WrapWhole("ééé", 2), (Lines{"éé", "é"}));
}
