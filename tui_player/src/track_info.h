/*
 * vibe-player
 * tui_player/src/track_info.h
 *
 * Details of a track for tui-player's song info pop-up: what the main screen
 * doesn't show.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TRACK_INFO_H
#define TRACK_INFO_H

#include "metadata.h"

#include <string>
#include <vector>

struct InfoEntry
{
    std::string label;
    std::string value;
};

// Reads the details from the track's file, most important first. Leaves out
// whatever the file doesn't say. The text is safe to show on a terminal.
std::vector<InfoEntry> LoadTrackInfo(const TrackMetadata &track);

// Splits text into lines at most width columns wide without leaving any of it
// out: at spaces and after slashes where possible, else in the middle of a word.
std::vector<std::string> WrapWhole(const std::string &text, size_t width);

#endif // TRACK_INFO_H
