/*
 * vibe-player
 * tests/unit/test_image.cpp
 *
 * Decoding and scaling album art.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "image.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace
{
using Bytes = std::vector<uint8_t>;
using Pixel = std::array<int, 4>;

Bytes Media(const std::string &name)
{
    const std::string text = ReadFile(std::string(TEST_MEDIA_DIR) + "/" + name);
    return {text.begin(), text.end()};
}

Pixel At(const Image &image, int x, int y)
{
    const size_t i = static_cast<size_t>(y * image.width + x) * 4;
    return {image.rgba[i], image.rgba[i + 1], image.rgba[i + 2], image.rgba[i + 3]};
}

void ExpectNear(const Pixel &pixel, const Pixel &expected, int tolerance)
{
    for (size_t i = 0; i < 4; ++i)
        EXPECT_NEAR(pixel[i], expected[i], tolerance) << "channel " << i;
}

Image Filled(int width, int height, const Bytes &pixel)
{
    Image image{width, height, {}};
    for (int i = 0; i < width * height; ++i)
        image.rgba.insert(image.rgba.end(), pixel.begin(), pixel.end());
    return image;
}
} // namespace

TEST(DecodeImage, ReadsEachFormat)
{
    // Red and green above blue and white
    for (const char *name : {"squares.jpg", "squares.png", "squares.webp", "squares-cmyk.jpg"})
    {
        SCOPED_TRACE(name);
        std::string problem;
        const auto image = DecodeImage(Media(name), problem);
        ASSERT_TRUE(image) << problem;
        ASSERT_EQ(image->width, 32);
        ASSERT_EQ(image->height, 32);
        ASSERT_EQ(image->rgba.size(), 32u * 32 * 4);
        const int tolerance = std::string(name).ends_with("jpg") ? 6 : 0;
        ExpectNear(At(*image, 5, 5), {255, 0, 0, 255}, tolerance);
        ExpectNear(At(*image, 26, 5), {0, 255, 0, 255}, tolerance);
        ExpectNear(At(*image, 5, 26), {0, 0, 255, 255}, tolerance);
        ExpectNear(At(*image, 26, 26), {255, 255, 255, 255}, tolerance);
    }
}

TEST(DecodeImage, SaysWhatIsWrong)
{
    std::string problem;
    for (const std::string text : {"", "GIF89a", "RIFF1234WAVE", "RIFF"})
    {
        EXPECT_FALSE(DecodeImage(Bytes(text.begin(), text.end()), problem));
        EXPECT_EQ(problem, "it is not a JPEG, PNG or WebP image");
    }
    for (const char *name : {"squares.jpg", "squares.png", "squares.webp"})
    {
        Bytes data = Media(name);
        data.resize(20);
        problem.clear();
        EXPECT_FALSE(DecodeImage(data, problem)) << name;
        EXPECT_FALSE(problem.empty()) << name;
    }
}

TEST(DecodeImage, ShowsWhatThereIsOfAJpeg)
{
    Bytes data = Media("squares.jpg");
    data.resize(data.size() - 10);
    std::string problem;
    const auto image = DecodeImage(data, problem);
    ASSERT_TRUE(image) << problem;
    ExpectNear(At(*image, 5, 5), {255, 0, 0, 255}, 6);
}

TEST(DecodeImage, RefusesHugeSizes)
{
    // Change the size in the header, which follows the FF C0 marker
    Bytes data = Media("squares.jpg");
    size_t frame = 0;
    while (frame + 9 < data.size() && (data[frame] != 0xFF || data[frame + 1] != 0xC0))
        ++frame;
    ASSERT_LT(frame + 9, data.size());
    data[frame + 5] = data[frame + 7] = 0xEA;
    data[frame + 6] = data[frame + 8] = 0x60;
    std::string problem;
    EXPECT_FALSE(DecodeImage(data, problem));
    EXPECT_EQ(problem, "its size, 60000 x 60000, is not supported");
}

TEST(ScaleImage, BlendsPixels)
{
    // An edge stays where it is, but gets softer
    Image edge = Filled(4, 1, {0, 0, 0, 255});
    const Image white = Filled(4, 1, {240, 240, 240, 255});
    edge.rgba.insert(edge.rgba.end(), white.rgba.begin(), white.rgba.end());
    edge.width = 8;
    const Image half = ScaleImage(edge, 4, 1);
    EXPECT_EQ(At(half, 0, 0)[0], 0);
    EXPECT_EQ(At(half, 1, 0)[0], 30);
    EXPECT_EQ(At(half, 2, 0)[0], 210);
    EXPECT_EQ(At(half, 3, 0)[0], 240);
    // The middle pixel is half of each neighbor
    const Image third = ScaleImage(Image{2, 1, {0, 0, 0, 255, 200, 200, 200, 255}}, 3, 1);
    EXPECT_EQ(third.rgba, (Bytes{0, 0, 0, 255, 100, 100, 100, 255, 200, 200, 200, 255}));
}

TEST(ScaleImage, TurnsFineLinesIntoAnEvenColor)
{
    Image lines{1400, 1, {}};
    for (int x = 0; x < lines.width; ++x)
        lines.rgba.insert(lines.rgba.end(), {static_cast<uint8_t>(x % 14 < 7 ? 200 : 0), 0, 0, 255});
    const Image scaled = ScaleImage(lines, 60, 1);
    for (int x = 2; x < 58; ++x)
        EXPECT_NEAR(At(scaled, x, 0)[0], 100, 12) << x;
}

TEST(ScaleImage, KeepsPlainColorsAtAnySize)
{
    const Image plain = Filled(7, 5, {12, 200, 255, 255});
    for (const auto &[width, height] : {std::pair(1, 1), {3, 2}, {7, 5}, {8, 40}, {100, 3}, {0, -1}})
    {
        const Image scaled = ScaleImage(plain, width, height);
        EXPECT_EQ(scaled.width, std::max(1, width));
        EXPECT_EQ(scaled.height, std::max(1, height));
        EXPECT_EQ(scaled.rgba, Filled(scaled.width, scaled.height, {12, 200, 255, 255}).rgba) << width << " x " << height;
    }
}

TEST(ScaleImage, IgnoresTheColorOfClearPixels)
{
    const Image scaled = ScaleImage(Image{2, 1, {100, 50, 0, 255, 255, 255, 255, 0}}, 1, 1);
    EXPECT_EQ(scaled.rgba, (Bytes{100, 50, 0, 128}));
    EXPECT_EQ(ScaleImage(Filled(4, 4, {9, 9, 9, 0}), 2, 2).rgba, Bytes(16, 0));
}

TEST(ShrinkToFit, KeepsTheShape)
{
    const Image wide = ShrinkToFit(Filled(40, 20, {1, 2, 3, 255}), 10);
    EXPECT_EQ(wide.width, 10);
    EXPECT_EQ(wide.height, 5);
    EXPECT_EQ(ShrinkToFit(Filled(4, 9, {1, 2, 3, 255}), 10).height, 9);
    EXPECT_EQ(ShrinkToFit(Filled(500, 1, {1, 2, 3, 255}), 10).height, 1);
}
