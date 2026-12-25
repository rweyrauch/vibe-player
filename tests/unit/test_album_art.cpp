/*
 * vibe-player
 * tests/unit/test_album_art.cpp
 *
 * Finding album art in tracks and their folders.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "album_art.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

namespace
{
std::string Media(const std::string &name)
{
    return std::string(TEST_MEDIA_DIR) + "/" + name;
}
} // namespace

TEST(FindCoverFiles, PutsTheMostLikelyFirst)
{
    const TempDir dir;
    for (const char *name : {"front.png", "Folder.JPG", "cover.webp", "COVER.jpeg", "back.jpg", "cover.gif", "cover",
                             "my cover.jpg", "AlbumArtSmall.jpg", "albumart.png", "cover.jpg.bak", ".jpg"})
        WriteFile(dir.file(name), "x");
    std::filesystem::create_directory(dir.file("cover.jpg")); // Not a file
    EXPECT_EQ(FindCoverFiles(dir.file("song.mp3")),
              (std::vector<std::string>{dir.file("COVER.jpeg"), dir.file("cover.webp"), dir.file("Folder.JPG"),
                                        dir.file("front.png"), dir.file("albumart.png")}));
    EXPECT_TRUE(FindCoverFiles(dir.file("missing/song.mp3")).empty());
}

TEST(LoadAlbumArt, TakesTheEmbeddedPictureFirst)
{
    const TempDir dir;
    std::filesystem::copy_file(Media("cover.ogg"), dir.file("with.ogg"));
    const auto embedded = LoadAlbumArt(dir.file("with.ogg"));
    ASSERT_TRUE(embedded);
    EXPECT_FALSE(LoadAlbumArt(dir.file("without.wav")));

    std::filesystem::copy_file(Media("squares.png"), dir.file("folder.png"));
    const auto still_embedded = LoadAlbumArt(dir.file("with.ogg"));
    ASSERT_TRUE(still_embedded);
    EXPECT_EQ(still_embedded->rgba, embedded->rgba);
    const auto from_folder = LoadAlbumArt(dir.file("without.wav"));
    ASSERT_TRUE(from_folder);
    EXPECT_EQ(from_folder->width, 32);
    EXPECT_NE(from_folder->rgba, embedded->rgba);
}

TEST(LoadAlbumArt, SkipsImagesItCannotShow)
{
    const TempDir dir;
    WriteFile(dir.file("cover.jpg"), "not an image");
    WriteFile(dir.file("cover.png"), "");
    EXPECT_FALSE(LoadAlbumArt(dir.file("song.wav")));
    std::filesystem::copy_file(Media("squares.webp"), dir.file("front.webp"));
    EXPECT_TRUE(LoadAlbumArt(dir.file("song.wav")));
}
