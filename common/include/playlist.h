/*
 * vibe-player
 * common/include/playlist.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef PLAYLIST_H
#define PLAYLIST_H

#include "metadata.h"
#include <string>
#include <vector>
#include <optional>
#include <utility>

enum class PlaylistFormat {
    TEXT,
    M3U,
    AUTO_DETECT
};

class Playlist {
public:
    // Construction
    static std::optional<Playlist> fromFile(const std::string& filepath);
    static std::optional<Playlist> fromTextFile(const std::string& filepath);
    // Parses playlist text: one path per line, blank lines and lines starting
    // with '#' ignored. Rejects binary data (such as an audio file passed by
    // mistake). source_name is used in error messages. The comments that toM3u()
    // writes are kept in prompts() and reasons().
    static std::optional<Playlist> fromText(const std::string& content,
                                            const std::string& base_path,
                                            const std::string& source_name);
    static std::optional<Playlist> fromPaths(const std::vector<std::string>& paths, const std::string& base_path = "");
    static Playlist fromTracks(const std::vector<TrackMetadata>& tracks);

    // Serialization. Paths are absolute, or relative to a folder if one is given
    // ("." is the current one). M3U also has the prompts and the tracks' reasons, as
    // comments.
    std::string toText(const std::string& relative_to = "") const;
    std::string toM3u(const std::string& relative_to = "") const;
    // With relative_paths, they are relative to the folder of the file
    bool saveToFile(const std::string& filepath, PlaylistFormat format = PlaylistFormat::TEXT,
                    bool relative_paths = false) const;

    // Navigation. Indexes are places in the playlist as written; shuffling
    // changes only the order in which advance() and the like go through them.
    const TrackMetadata& current() const;
    const std::string& currentPath() const;
    bool advance();
    bool previous();
    bool hasPrevious() const;
    bool hasNext() const;
    size_t size() const;
    size_t currentIndex() const;
    void setIndex(size_t index);
    void reset();  // Go to the first track to play

    // The tracks before and after the current one in play order, if any
    std::optional<size_t> nextIndex() const;
    std::optional<size_t> previousIndex() const;
    size_t firstIndex() const;

    // Shuffled, every other track follows the current one once, in random order.
    // Turning it off goes on from the current track in the playlist's own order.
    void setShuffle(bool shuffle);
    bool shuffled() const { return !order_.empty(); }
    // The play order, to restore later; empty unless shuffled. An order that
    // doesn't list every track exactly once is ignored.
    const std::vector<size_t>& playOrder() const { return order_; }
    void setPlayOrder(const std::vector<size_t>& order);
    // When shuffled, has this track play right after the current one, so that
    // jumping to it doesn't pass over the tracks still to come
    void bringForward(size_t index);

    // Puts a track before the others and makes it the current one. Ends shuffling.
    void prepend(const TrackMetadata& track);
    // Takes a track out. The current one stays the same, or is the one that follows if
    // it was that.
    void remove(size_t index);

    // Access
    const std::vector<TrackMetadata>& tracks() const { return tracks_; }
    const std::vector<std::string>& paths() const { return paths_; }
    // The files themselves: relative paths and symbolic links are followed. One
    // that doesn't exist stays as it is written.
    std::vector<std::string> resolvedPaths() const;

    // What the playlist was made from, the oldest first
    const std::vector<std::string>& prompts() const { return prompts_; }
    void setPrompts(std::vector<std::string> prompts) { prompts_ = std::move(prompts); }
    // Why each of paths() was chosen, as a playlist file says; empty where it doesn't.
    // Safe to print, like the prompts from a file.
    const std::vector<std::string>& reasons() const { return reasons_; }

    // Metadata extraction
    void extractAllMetadata();

    // Metadata
    std::string version() const { return "1.0"; }
    bool empty() const { return tracks_.empty() && paths_.empty(); }

private:
    Playlist(const std::vector<TrackMetadata>& tracks);
    Playlist(const std::vector<std::string>& paths, std::string base_path);

    size_t indexAt(size_t position) const; // of the track at a place in play order
    std::string resolvePath(const std::string& path) const;

    std::vector<TrackMetadata> tracks_;
    std::vector<std::string> paths_;
    std::vector<std::string> prompts_;
    std::vector<std::string> reasons_; // for each of paths_, or none at all
    std::string base_path_;
    std::vector<size_t> order_; // the tracks in play order; empty unless shuffled
    size_t position_ = 0;       // of the current track, in play order
};

#endif // PLAYLIST_H
