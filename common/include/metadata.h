/*
 * vibe-player
 * common/include/metadata.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef METADATA_H
#define METADATA_H

#include <string>
#include <vector>
#include <optional>
#include <nlohmann/json.hpp>

struct TrackMetadata {
    std::string filepath;          // Full path, exactly as on disk (may not be valid UTF-8)
    std::string filename;          // Filename only, sanitized to UTF-8 (for display)
    std::optional<std::string> title;
    std::optional<std::string> artist;
    std::optional<std::string> album;
    std::optional<std::string> genre;
    std::optional<int> year;
    int64_t duration_ms = 0;       // Duration in milliseconds
    int64_t file_mtime = 0;        // Last modification time in ns (for cache invalidation)
    std::string reason;            // Why it was chosen for a playlist. Not from the file, and not cached.

    // Convert to JSON
    nlohmann::json toJson() const;

    // Parse from JSON
    static std::optional<TrackMetadata> fromJson(const nlohmann::json& json);
};

class MetadataExtractor {
public:
    // Extract metadata from a single audio file
    static std::optional<TrackMetadata> extract(const std::string& filepath, bool verbose = false);

    // Extract metadata from all files in a directory. With previous (an earlier
    // scan, e.g. from the cache), a file whose modification time is unchanged
    // reuses its earlier entry instead of being read again; *reused then counts them.
    static std::vector<TrackMetadata> extractFromDirectory(
        const std::string& directory_path,
        bool recursive = true,
        bool verbose = false,
        const std::vector<TrackMetadata>* previous = nullptr,
        size_t* reused = nullptr
    );

    // Get file modification time in nanoseconds (0 if the file can't be read)
    static int64_t getFileModificationTime(const std::string& filepath);
};

#endif // METADATA_H
