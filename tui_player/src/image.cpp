/*
 * vibe-player
 * tui_player/src/image.cpp
 *
 * Decodes album art and scales it to the size it is drawn at.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "image.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>

#include <png.h>
#include <turbojpeg.h>
#include <webp/decode.h>

namespace
{
// A small file can claim to be a huge image. This many take 200 MB.
constexpr int64_t kMostPixels = 50'000'000;

// Makes room for the pixels; nothing if the size makes no sense
std::optional<Image> EmptyImage(int64_t width, int64_t height, std::string &problem)
{
    if (width <= 0 || height <= 0 || width > kMostPixels || height > kMostPixels || width * height > kMostPixels)
    {
        problem = "its size, " + std::to_string(width) + " x " + std::to_string(height) + ", is not supported";
        return std::nullopt;
    }
    Image image;
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.rgba.resize(static_cast<size_t>(width * height) * 4);
    return image;
}

std::optional<Image> DecodeJpeg(std::span<const uint8_t> data, std::string &problem)
{
    struct Destroy
    {
        void operator()(void *handle) const { tjDestroy(handle); }
    };
    const std::unique_ptr<std::remove_pointer_t<tjhandle>, Destroy> decoder(tjInitDecompress());
    int width = 0, height = 0, subsampling = 0, colors = 0;
    if (!decoder || tjDecompressHeader3(decoder.get(), data.data(), data.size(), &width, &height, &subsampling, &colors) != 0)
    {
        problem = tjGetErrorStr2(decoder.get());
        return std::nullopt;
    }
    std::optional<Image> image = EmptyImage(width, height, problem);
    if (!image)
    {
        return std::nullopt;
    }
    // The library doesn't turn the colors of printing into those of a screen
    const bool is_cmyk = colors == TJCS_CMYK || colors == TJCS_YCCK;
    if (tjDecompress2(decoder.get(), data.data(), data.size(), image->rgba.data(), width, 0, height,
                      is_cmyk ? TJPF_CMYK : TJPF_RGBA, TJFLAG_LIMITSCANS) != 0 &&
        tjGetErrorCode(decoder.get()) != TJERR_WARNING) // Such as a missing end: show what there is
    {
        problem = tjGetErrorStr2(decoder.get());
        return std::nullopt;
    }
    if (is_cmyk)
    {
        // Programs store these inverted: 255 is no ink
        for (size_t i = 0; i < image->rgba.size(); i += 4)
        {
            const int black = image->rgba[i + 3];
            for (size_t color = 0; color < 3; ++color)
            {
                image->rgba[i + color] = static_cast<uint8_t>(image->rgba[i + color] * black / 255);
            }
            image->rgba[i + 3] = 255;
        }
    }
    return image;
}

std::optional<Image> DecodePng(std::span<const uint8_t> data, std::string &problem)
{
    png_image png = {};
    png.version = PNG_IMAGE_VERSION;
    std::optional<Image> image;
    if (png_image_begin_read_from_memory(&png, data.data(), data.size()) != 0)
    {
        image = EmptyImage(png.width, png.height, problem);
        png.format = PNG_FORMAT_RGBA;
        if (image && png_image_finish_read(&png, nullptr, image->rgba.data(), 0, nullptr) == 0)
        {
            image.reset();
        }
    }
    if (!image && problem.empty())
    {
        problem = static_cast<const char *>(png.message);
    }
    png_image_free(&png);
    return image;
}

std::optional<Image> DecodeWebp(std::span<const uint8_t> data, std::string &problem)
{
    int width = 0, height = 0;
    if (WebPGetInfo(data.data(), data.size(), &width, &height) == 0)
    {
        problem = "the WebP image is damaged";
        return std::nullopt;
    }
    std::optional<Image> image = EmptyImage(width, height, problem);
    if (image && !WebPDecodeRGBAInto(data.data(), data.size(), image->rgba.data(), image->rgba.size(), width * 4))
    {
        problem = "the WebP image is damaged or animated";
        return std::nullopt;
    }
    return image;
}

// Which pixels along one side make up a pixel of the result, and how much of each
struct Mix
{
    size_t first = 0;
    std::vector<float> parts; // that add up to 1
};

std::vector<Mix> MixesFor(int from, int to)
{
    const double ratio = static_cast<double>(from) / to;
    std::vector<Mix> mixes(static_cast<size_t>(to));
    for (int i = 0; i < to; ++i)
    {
        // When enlarging, the two nearest. When shrinking, also some beyond the ones it
        // covers: with only those, fine lines become broad stripes. The nearest count most.
        const double middle = (i + 0.5) * ratio;
        const double reach = std::max(ratio, 1.0);
        const int first = std::clamp(static_cast<int>(std::floor(middle - reach)), 0, from - 1);
        const int last = std::clamp(static_cast<int>(std::ceil(middle + reach)) - 1, first, from - 1);
        Mix &mix = mixes[static_cast<size_t>(i)];
        mix.first = static_cast<size_t>(first);
        double total = 0;
        for (int j = first; j <= last; ++j)
        {
            const double part = std::max(0.0, 1.0 - std::abs(j + 0.5 - middle) / reach);
            mix.parts.push_back(static_cast<float>(part));
            total += part;
        }
        for (float &part : mix.parts)
        {
            part /= static_cast<float>(total);
        }
    }
    return mixes;
}
} // namespace

std::optional<Image> DecodeImage(std::span<const uint8_t> data, std::string &problem)
{
    problem.clear();
    const std::string_view text(reinterpret_cast<const char *>(data.data()), data.size());
    if (text.starts_with("\xFF\xD8"))
    {
        return DecodeJpeg(data, problem);
    }
    if (text.starts_with("\x89PNG"))
    {
        return DecodePng(data, problem);
    }
    if (text.starts_with("RIFF") && text.size() >= 12 && text.substr(8, 4) == "WEBP")
    {
        return DecodeWebp(data, problem);
    }
    problem = "it is not a JPEG, PNG or WebP image";
    return std::nullopt;
}

Image ScaleImage(const Image &image, int width, int height)
{
    width = std::max(1, width);
    height = std::max(1, height);
    if (image.rgba.empty() || (width == image.width && height == image.height))
    {
        return image;
    }

    // First the width and then the height. Colors count by how opaque they are, or
    // see-through pixels, which can have any color, would show at the edges.
    const auto columns = static_cast<size_t>(width), rows = static_cast<size_t>(height);
    const auto old_columns = static_cast<size_t>(image.width), old_rows = static_cast<size_t>(image.height);
    const std::vector<Mix> across = MixesFor(image.width, width), down = MixesFor(image.height, height);
    std::vector<float> narrowed(columns * old_rows * 4);
    for (size_t y = 0; y < old_rows; ++y)
    {
        for (size_t x = 0; x < columns; ++x)
        {
            float *to = &narrowed[(y * columns + x) * 4];
            const uint8_t *from = &image.rgba[(y * old_columns + across[x].first) * 4];
            for (const float part : across[x].parts)
            {
                const float opaque = part * static_cast<float>(from[3]) / 255.0f;
                to[0] += opaque * static_cast<float>(from[0]);
                to[1] += opaque * static_cast<float>(from[1]);
                to[2] += opaque * static_cast<float>(from[2]);
                to[3] += opaque;
                from += 4;
            }
        }
    }

    Image result;
    result.width = width;
    result.height = height;
    result.rgba.resize(columns * rows * 4);
    std::vector<float> line(columns * 4);
    for (size_t y = 0; y < rows; ++y)
    {
        std::ranges::fill(line, 0.0f);
        const float *from = &narrowed[down[y].first * columns * 4];
        for (const float part : down[y].parts)
        {
            for (float &value : line)
            {
                value += part * *from++;
            }
        }
        uint8_t *to = &result.rgba[y * columns * 4];
        for (size_t i = 0; i < line.size(); i += 4)
        {
            const float opaque = line[i + 3];
            for (size_t color = 0; color < 3; ++color)
            {
                const float value = opaque > 0.0f ? line[i + color] / opaque : 0.0f;
                to[i + color] = static_cast<uint8_t>(std::clamp(value + 0.5f, 0.0f, 255.0f));
            }
            to[i + 3] = static_cast<uint8_t>(std::clamp(opaque * 255.0f + 0.5f, 0.0f, 255.0f));
        }
    }
    return result;
}

Image ShrinkToFit(Image image, int longest_side)
{
    const int longest = std::max(image.width, image.height);
    if (longest <= longest_side)
    {
        return image;
    }
    const double scale = static_cast<double>(longest_side) / longest;
    return ScaleImage(image, static_cast<int>(std::lround(image.width * scale)),
                      static_cast<int>(std::lround(image.height * scale)));
}
