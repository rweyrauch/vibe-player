/*
 * vibe-player
 * list/src/playlist_maker.h
 *
 * Makes playlists from a library: with a backend or without, and then to length,
 * with variety and in order. Knows nothing about options or the terminal.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYLIST_MAKER_H
#define PLAYLIST_MAKER_H

#include "ai_backend.h"
#include "metadata.h"
#include "playlist.h"
#include "playlist_length.h"
#include "reporter.h"
#include "tag_filter.h"
#include "variety.h"

#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

// Which backend to use, and how. The values are those of the command-line options.
struct BackendOptions
{
    std::string type = "claude"; // or chatgpt, llamacpp or keyword
    std::string claude_model = "fast";
    std::string chatgpt_model = "fast";
    std::string llama_model_path;
    int llama_context_size = 4096;
    int llama_threads = 4;
};

struct PlaylistRequest
{
    // With a backend: what to look for. One of these is enough.
    std::string prompt;                // Must be valid UTF-8
    std::optional<TrackMetadata> like; // Goes first in the playlist
    // A playlist to change as the prompt says, instead of making a new one. Its tracks
    // can be kept even if they aren't in the library. Not together with like.
    std::vector<TrackMetadata> refine;
    // Tracks to have in the playlist, whatever the backend chooses and whatever the limits
    std::vector<TrackMetadata> pinned;

    PlaylistLength length;
    VarietyRules variety;
    bool shuffle = false;
    bool verbose = false;
    bool reasons = false; // Have the backend say why it chose each track, in its reason
};

// Every track in a folder, from the cache where the files haven't changed
std::vector<TrackMetadata> LoadLibrary(const std::string &path, bool force_rescan, bool verbose);

// Leaves only the tracks that pass the filter. Reports an error and returns false
// if there are none.
bool ApplyFilter(const TagFilter &filter, std::vector<TrackMetadata> &tracks, const Reporter &reporter);

// The tracks of a playlist that is to be refined, with the library's tags and paths
// where it has them; the tags of others are read from their files. They keep the reasons
// that the playlist gives. Tracks that can't be
// read or don't pass the filter are left out, with a message. Reports an error and
// returns nothing if there are none left. Needs the library as it was before filtering.
std::optional<std::vector<TrackMetadata>> TracksToRefine(const Playlist &playlist,
                                                         const std::vector<TrackMetadata> &library,
                                                         const TagFilter &filter, const Reporter &reporter);

// Reports what is wrong and returns nothing if the backend can't be used. API keys
// come from the environment.
std::unique_ptr<AIBackend> CreateBackend(const BackendOptions &options, const Reporter &reporter);

// Makes a playlist of tracks from the library. Without a backend (nullptr), it takes
// all of them, as far as the length and the rules allow. Reports an error and returns
// nothing if that fails. When stopped, it returns nothing, usually without an error.
std::optional<std::vector<TrackMetadata>> MakePlaylist(AIBackend *backend, const std::vector<TrackMetadata> &library,
                                                       const PlaylistRequest &request, const Reporter &reporter,
                                                       const std::stop_token &stop = {});

// The format for a file of this name: M3U for .m3u and .m3u8, otherwise text
PlaylistFormat FormatForFile(const std::string &filename);

#endif // PLAYLIST_MAKER_H
