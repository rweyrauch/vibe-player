/*
 * vibe-player
 * common/src/metadata_cache.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "metadata_cache.h"
#include "text_util.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <sstream>
#include <iomanip>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

// Bump when cached data changes meaning, so old caches are rebuilt.
// 2: tags are stored as UTF-8 (version 1 dropped non-ASCII characters).
// 3: file_mtime is in nanoseconds (was seconds).
static constexpr int CACHE_VERSION = 3;

static std::string defaultCacheDir()
{
    const char *home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.cache/vibe-player";
}

// Symlinks are deliberately not resolved: cached track paths keep the prefix
// the library was scanned under, and the playlists written from them should
// too.
std::string MetadataCache::normalizeLibraryPath(const std::string &library_path)
{
    namespace fs = std::filesystem;
    fs::path p = fs::absolute(library_path).lexically_normal();
    if (p.has_relative_path() && !p.has_filename())
    {
        p = p.parent_path(); // drop the trailing separator
    }
    return p.string();
}

MetadataCache::MetadataCache(const std::string &cache_dir)
    : cache_dir_(cache_dir.empty() ? defaultCacheDir() : cache_dir)
{
    ensureCacheDirectoryExists();
}

std::string MetadataCache::hashLibraryPath(const std::string &library_path) const
{
    // Simple hash function for library path (for cache filename)
    std::hash<std::string> hasher;
    size_t hash = hasher(normalizeLibraryPath(library_path));
    std::ostringstream oss;
    oss << std::hex << hash;
    return oss.str();
}

std::string MetadataCache::getCachePath(const std::string &library_path) const
{
    return cache_dir_ + "/metadata_" + hashLibraryPath(library_path) + ".json";
}

void MetadataCache::ensureCacheDirectoryExists()
{
    namespace fs = std::filesystem;
    try
    {
        if (!fs::exists(cache_dir_))
        {
            fs::create_directories(cache_dir_);
        }
    }
    catch (const fs::filesystem_error &e)
    {
        std::cerr << "Warning: Could not create cache directory: " << e.what() << std::endl;
    }
}

std::optional<std::vector<TrackMetadata>> MetadataCache::load(const std::string &library_path)
{
    namespace fs = std::filesystem;

    std::string cache_path = getCachePath(library_path);

    if (!fs::exists(cache_path))
    {
        return std::nullopt;
    }

    try
    {
        std::ifstream file(cache_path);
        if (!file.is_open())
        {
            return std::nullopt;
        }

        json cache_json;
        file >> cache_json;

        // Validate version
        if (!cache_json.contains("version") || cache_json["version"] != CACHE_VERSION)
        {
            std::cerr << "Warning: Cache version mismatch, ignoring cache" << std::endl;
            return std::nullopt;
        }

        // Validate library path matches
        if (!cache_json.contains("library_path") ||
            cache_json["library_path"] != normalizeLibraryPath(library_path))
        {
            return std::nullopt;
        }

        // Extract tracks
        std::vector<TrackMetadata> tracks;
        if (cache_json.contains("tracks"))
        {
            for (const auto &track_json : cache_json["tracks"])
            {
                auto track = TrackMetadata::fromJson(track_json);
                if (track)
                {
                    tracks.push_back(*track);
                }
            }
        }

        return tracks;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Error reading cache: " << e.what() << std::endl;
        return std::nullopt;
    }
}

bool MetadataCache::save(const std::string &library_path, const std::vector<TrackMetadata> &tracks)
{
    namespace fs = std::filesystem;

    std::string cache_path = getCachePath(library_path);

    try
    {
        json cache_json;
        cache_json["version"] = CACHE_VERSION;
        cache_json["library_path"] = normalizeLibraryPath(library_path);
        cache_json["last_scan"] = std::time(nullptr);

        json tracks_json = json::array();
        for (const auto &track : tracks)
        {
            tracks_json.push_back(track.toJson());
        }
        cache_json["tracks"] = tracks_json;

        // Write to a temporary file and rename it into place, so an interrupted
        // write can't leave a truncated cache behind
        const std::string temp_path = cache_path + ".tmp";
        {
            std::ofstream file(temp_path);
            if (!file.is_open())
            {
                std::cerr << "Error: Could not write cache file: " << SafeText(temp_path) << std::endl;
                return false;
            }
            file << cache_json.dump(2);
            if (!file.flush())
            {
                std::cerr << "Error: Could not write cache file: " << SafeText(temp_path) << std::endl;
                file.close();
                fs::remove(temp_path);
                return false;
            }
        }
        fs::rename(temp_path, cache_path);
        return true;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Error writing cache: " << e.what() << std::endl;
        return false;
    }
}

void MetadataCache::clear(const std::string &library_path)
{
    namespace fs = std::filesystem;

    std::string cache_path = getCachePath(library_path);

    try
    {
        if (fs::exists(cache_path))
        {
            fs::remove(cache_path);
        }
    }
    catch (const fs::filesystem_error &e)
    {
        std::cerr << "Error clearing cache: " << e.what() << std::endl;
    }
}
