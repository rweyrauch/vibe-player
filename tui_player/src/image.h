/*
 * vibe-player
 * tui_player/src/image.h
 *
 * Decodes album art and scales it to the size it is drawn at.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef IMAGE_H
#define IMAGE_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct Image
{
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba; // 4 bytes per pixel, row by row without gaps
};

// Decodes a JPEG, PNG or WebP image, going by what the data looks like, as tags often
// name the wrong type. Returns nothing, and says why in problem, if it can't.
std::optional<Image> DecodeImage(std::span<const uint8_t> data, std::string &problem);

// The image at another size, of at least 1 x 1, with smooth edges
Image ScaleImage(const Image &image, int width, int height);

// The image, made smaller if either side is longer than this
Image ShrinkToFit(Image image, int longest_side);

#endif // IMAGE_H
