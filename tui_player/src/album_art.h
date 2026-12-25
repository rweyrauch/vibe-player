/*
 * vibe-player
 * tui_player/src/album_art.h
 *
 * Finds the album art of a track, in the file itself or in its folder.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef ALBUM_ART_H
#define ALBUM_ART_H

#include "image.h"

#include <optional>
#include <string>
#include <vector>

// The images in the track's folder that are named like a cover, such as cover.jpg or
// Folder.png, the most likely one first
std::vector<std::string> FindCoverFiles(const std::string &audio_path);

// The picture embedded in the track, or else the first cover in its folder that can be
// shown. Problems are logged.
std::optional<Image> LoadAlbumArt(const std::string &audio_path);

#endif // ALBUM_ART_H
