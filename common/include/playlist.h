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
    // mistake). source_name is used in error messages.
    static std::optional<Playlist> fromText(const std::string& content,
                                            const std::string& base_path,
                                            const std::string& source_name);
    static std::optional<Playlist> fromPaths(const std::vector<std::string>& paths, const std::string& base_path = "");
    static Playlist fromTracks(const std::vector<TrackMetadata>& tracks);

    // Serialization
    std::string toText() const;
    std::string toM3u() const;
    bool saveToFile(const std::string& filepath, PlaylistFormat format = PlaylistFormat::TEXT) const;

    // Navigation
    const TrackMetadata& current() const;
    const std::string& currentPath() const;
    bool advance();
    bool previous();
    bool hasPrevious() const;
    bool hasNext() const;
    size_t size() const;
    size_t currentIndex() const;
    void setIndex(size_t index);
    void reset();  // Reset to beginning

    // Access
    const std::vector<TrackMetadata>& tracks() const { return tracks_; }
    const std::vector<std::string>& paths() const { return paths_; }

    // Metadata extraction
    void extractAllMetadata();

    // Metadata
    std::string version() const { return "1.0"; }
    bool empty() const { return tracks_.empty() && paths_.empty(); }

private:
    Playlist(const std::vector<TrackMetadata>& tracks);
    Playlist(const std::vector<std::string>& paths, const std::string& base_path);

    std::string resolvePath(const std::string& path) const;

    std::vector<TrackMetadata> tracks_;
    std::vector<std::string> paths_;
    std::string base_path_;
    size_t current_index_;
};

#endif // PLAYLIST_H
