/*
 * vibe-player
 * common/src/metadata.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "metadata.h"
#include "text_util.h"

#include <fileref.h>
#include <tag.h>
#include <tpropertymap.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <unordered_map>
#include <iostream>
#include <sys/stat.h>

using json = nlohmann::json;

// Kept as a local name so existing callers read the same
static std::string sanitizeUtf8(const std::string &input)
{
    return SanitizeUtf8(input);
}

// JSON strings must be UTF-8, but a file name on Linux can be any bytes (e.g. an
// old Latin-1 rip). Such a path is stored as hex so it survives the round trip.
static std::string toHex(const std::string &bytes)
{
    static const char digits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (unsigned char c : bytes)
    {
        hex += digits[c >> 4];
        hex += digits[c & 0x0F];
    }
    return hex;
}

static std::optional<std::string> fromHex(const std::string &hex)
{
    if (hex.size() % 2 != 0)
    {
        return std::nullopt;
    }
    auto value = [](char c) -> int
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    };
    std::string bytes;
    bytes.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2)
    {
        int hi = value(hex[i]);
        int lo = value(hex[i + 1]);
        if (hi < 0 || lo < 0)
        {
            return std::nullopt;
        }
        bytes += static_cast<char>((hi << 4) | lo);
    }
    return bytes;
}

nlohmann::json TrackMetadata::toJson() const
{
    json j;
    const std::string readable_path = sanitizeUtf8(filepath);
    j["filepath"] = readable_path;
    if (readable_path != filepath)
    {
        // Not valid UTF-8: "filepath" is only for reading, this is the real path
        j["filepath_hex"] = toHex(filepath);
    }
    j["filename"] = filename;

    if (title)
    {
        j["title"] = *title;
    }
    else
    {
        j["title"] = nullptr;
    }

    if (artist)
    {
        j["artist"] = *artist;
    }
    else
    {
        j["artist"] = nullptr;
    }

    if (album)
    {
        j["album"] = *album;
    }
    else
    {
        j["album"] = nullptr;
    }

    if (genre)
    {
        j["genre"] = *genre;
    }
    else
    {
        j["genre"] = nullptr;
    }

    if (year)
    {
        j["year"] = *year;
    }
    else
    {
        j["year"] = nullptr;
    }

    j["duration_ms"] = duration_ms;
    j["file_mtime"] = file_mtime;
    return j;
}

std::optional<TrackMetadata> TrackMetadata::fromJson(const nlohmann::json &j)
{
    try
    {
        TrackMetadata metadata;
        metadata.filepath = j.at("filepath").get<std::string>();
        if (j.contains("filepath_hex"))
        {
            auto raw = fromHex(j["filepath_hex"].get<std::string>());
            if (!raw)
            {
                throw std::runtime_error("invalid filepath_hex");
            }
            metadata.filepath = *raw;
        }
        // Cleaned again on load: caches written by older versions kept control characters
        metadata.filename = SafeText(j.at("filename").get<std::string>());

        // Optional tags may be null or missing altogether (operator[] on a
        // const json with a missing key is undefined behaviour, so look first)
        auto present = [&j](const char *key) { return j.contains(key) && !j[key].is_null(); };
        if (present("title"))
        {
            metadata.title = SafeText(j["title"].get<std::string>());
        }
        if (present("artist"))
        {
            metadata.artist = SafeText(j["artist"].get<std::string>());
        }
        if (present("album"))
        {
            metadata.album = SafeText(j["album"].get<std::string>());
        }
        if (present("genre"))
        {
            metadata.genre = SafeText(j["genre"].get<std::string>());
        }
        if (present("year"))
        {
            metadata.year = j["year"].get<int>();
        }

        metadata.duration_ms = j.at("duration_ms").get<int64_t>();
        metadata.file_mtime = j.at("file_mtime").get<int64_t>();

        return metadata;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Error parsing metadata JSON: " << e.what() << std::endl;
        return std::nullopt;
    }
}

std::optional<TrackMetadata> MetadataExtractor::extract(const std::string &filepath, bool /*verbose*/)
{
    namespace fs = std::filesystem;

    // Check if file exists. A path that can't be looked up (too long, or in a
    // folder without permission) counts as missing.
    std::error_code ec;
    if (!fs::exists(filepath, ec))
    {
        return std::nullopt;
    }

    // Keep the real path (any bytes) so the file can be opened; strings derived
    // from it for display and for the AI backends are sanitized to UTF-8
    std::string clean_filepath = sanitizeUtf8(filepath);

    TagLib::FileRef file(filepath.c_str());

    TrackMetadata metadata;
    metadata.filepath = filepath;
    metadata.filename = SafeText(fs::path(clean_filepath).filename().string());
    metadata.file_mtime = getFileModificationTime(filepath);

    if (file.isNull())
    {
        // File couldn't be opened, but use filename as fallback
        metadata.title = SafeText(fs::path(clean_filepath).stem().string());
        metadata.duration_ms = 0;
        return std::nullopt;
    }

    // Extract tags
    if (file.tag())
    {
        TagLib::Tag *tag = file.tag();

        spdlog::info("Extracting metadata for file: {}", SafeText(clean_filepath));

        auto titleStr = tag->title().to8Bit(true);
        if (!titleStr.empty())
        {
            metadata.title = SafeText(titleStr);
            spdlog::info("Title: {}", *metadata.title);
        }

        auto artistStr = tag->artist().to8Bit(true);
        if (!artistStr.empty())
        {
            metadata.artist = SafeText(artistStr);
            spdlog::info("Artist: {}", *metadata.artist);
        }

        auto albumStr = tag->album().to8Bit(true);
        if (!albumStr.empty())
        {
            metadata.album = SafeText(albumStr);
            spdlog::info("Album: {}", *metadata.album);
        }

        auto genreStr = tag->genre().to8Bit(true);
        if (!genreStr.empty())
        {
            metadata.genre = SafeText(genreStr);
        }

        if (tag->year() > 0)
        {
            metadata.year = tag->year();
        }
    }

    // Fallback: if no title found, use filename
    if (!metadata.title)
    {
        metadata.title = SafeText(fs::path(clean_filepath).stem().string());
    }

    // Get duration from audio properties. TagLib opens some files that hold no
    // audio at all (any data named .mp3, for instance) and finds no length:
    // those are not tracks.
    metadata.duration_ms = file.audioProperties() ? file.audioProperties()->lengthInMilliseconds() : 0;
    if (metadata.duration_ms <= 0)
    {
        spdlog::warn("No audio found in {}", SafeText(clean_filepath));
        return std::nullopt;
    }

    return metadata;
}

std::vector<TrackMetadata> MetadataExtractor::extractFromDirectory(
    const std::string &directory_path,
    bool recursive,
    bool verbose,
    const std::vector<TrackMetadata> *previous,
    size_t *reused)
{
    namespace fs = std::filesystem;

    std::vector<TrackMetadata> results;
    if (reused)
    {
        *reused = 0;
    }

    // Earlier entries by path, for reuse when a file hasn't changed
    std::unordered_map<std::string, const TrackMetadata *> earlier;
    if (previous)
    {
        earlier.reserve(previous->size());
        for (const auto &track : *previous)
        {
            earlier.emplace(track.filepath, &track);
        }
    }
    const std::vector<std::string> valid_extensions = {".wav", ".mp3", ".flac", ".ogg"};

    std::error_code ec;
    if (!fs::is_directory(directory_path, ec))
    {
        std::cerr << "Error: Directory does not exist: " << SafeText(directory_path) << std::endl;
        return results;
    }

    // skip_permission_denied (below) would skip an unreadable top folder silently,
    // so check that it can be opened first
    fs::directory_iterator probe(directory_path, ec);
    if (ec)
    {
        std::cerr << "Error: Cannot read directory " << SafeText(directory_path) << ": " << ec.message() << std::endl;
        return results;
    }

    // Adds one entry if it is an audio file. A problem with a single file is
    // logged and skipped, so it can't end the scan.
    auto consider = [&](const fs::directory_entry &entry)
    {
        std::error_code entry_ec;
        if (!entry.is_regular_file(entry_ec))
        {
            return;
        }

        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (std::find(valid_extensions.begin(), valid_extensions.end(), ext) == valid_extensions.end())
        {
            return;
        }

        const std::string path = entry.path().string();
        if (!earlier.empty())
        {
            auto found = earlier.find(path);
            if (found != earlier.end() && found->second->file_mtime == getFileModificationTime(path))
            {
                results.push_back(*found->second);
                if (reused)
                {
                    ++*reused;
                }
                return;
            }
        }

        try
        {
            auto metadata = extract(path, verbose);
            if (metadata)
            {
                results.push_back(*metadata);
            }
        }
        catch (const std::exception &e)
        {
            spdlog::warn("Skipping {}: {}", SafeText(path), e.what());
        }
    };

    // Folders that can't be opened (permission denied) are skipped rather than
    // ending the scan. Iterating with error codes means any other error stops the
    // scan with a warning, keeping the tracks found so far.
    const auto options = fs::directory_options::skip_permission_denied;
    if (recursive)
    {
        fs::recursive_directory_iterator it(directory_path, options, ec), end;
        for (; !ec && it != end; it.increment(ec))
        {
            consider(*it);
        }
    }
    else
    {
        fs::directory_iterator it(directory_path, options, ec), end;
        for (; !ec && it != end; it.increment(ec))
        {
            consider(*it);
        }
    }

    if (ec)
    {
        std::cerr << "Warning: Scan of " << SafeText(directory_path) << " stopped early: " << ec.message() << std::endl;
        spdlog::warn("Scan of {} stopped early: {}", directory_path, ec.message());
    }

    // Sort by filepath
    std::sort(results.begin(), results.end(),
              [](const TrackMetadata &a, const TrackMetadata &b)
              {
                  return a.filepath < b.filepath;
              });

    return results;
}

int64_t MetadataExtractor::getFileModificationTime(const std::string &filepath)
{
    struct stat st{};
    if (stat(filepath.c_str(), &st) == 0)
    {
        return static_cast<int64_t>(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
    }
    return 0;
}
