/*
 * vibe-player
 * common/include/metadata_cache.h
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef METADATA_CACHE_H
#define METADATA_CACHE_H

#include "metadata.h"
#include <string>
#include <vector>
#include <optional>

class MetadataCache {
public:
    MetadataCache(const std::string& cache_dir = "");

    // Load cached metadata for a library path
    std::optional<std::vector<TrackMetadata>> load(const std::string& library_path);

    // Save metadata to cache
    bool save(const std::string& library_path, const std::vector<TrackMetadata>& tracks);

    // Clear cache for a library path
    void clear(const std::string& library_path);

    // The form of a library path used to name and check its cache, and to scan
    // it: absolute, with ".", ".." and repeated separators removed, and no
    // trailing separator, so "Music", "./Music/" and "/home/me/Music" are the
    // same library. Lexical only: symlinks are not resolved.
    static std::string normalizeLibraryPath(const std::string& library_path);

private:
    std::string cache_dir_;
    std::string getCachePath(const std::string& library_path) const;
    void ensureCacheDirectoryExists();
    std::string hashLibraryPath(const std::string& library_path) const;
};

#endif // METADATA_CACHE_H
