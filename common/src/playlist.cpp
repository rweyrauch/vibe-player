/*
 * vibe-player
 * common/src/playlist.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playlist.h"
#include "text_util.h"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string_view>
#include <iostream>
#include <filesystem>
#include <numeric>
#include <random>
#include <utility>

Playlist::Playlist(const std::vector<TrackMetadata> &tracks)
    : tracks_(tracks)
{
}

Playlist::Playlist(const std::vector<std::string> &paths, std::string base_path)
    : paths_(paths), base_path_(std::move(base_path))
{
}

Playlist Playlist::fromTracks(const std::vector<TrackMetadata> &tracks)
{
    return Playlist(tracks);
}

std::string Playlist::resolvePath(const std::string &path) const
{
    namespace fs = std::filesystem;

    // Handle home directory expansion
    std::string resolved = path;
    if (path.starts_with("~/"))
    {
        const char *home = std::getenv("HOME");
        if (home)
        {
            resolved = std::string(home) + path.substr(1);
        }
    }

    // Return the canonical path of a file that exists. One that doesn't, or
    // can't be looked up, is returned as it is (loading it fails later).
    std::error_code ec;
    fs::path p(resolved);
    if (p.is_absolute())
    {
        const fs::path found = fs::canonical(p, ec);
        return ec ? resolved : found.string();
    }

    // Relative path - resolve against base_path_
    if (!base_path_.empty())
    {
        fs::path base(base_path_);
        fs::path full = base / p;
        const fs::path found = fs::canonical(full, ec);
        if (!ec)
        {
            return found.string();
        }
    }

    // Try current working directory as fallback
    const fs::path found = fs::canonical(p, ec);
    return ec ? resolved : found.string();
}

std::vector<std::string> Playlist::resolvedPaths() const
{
    std::vector<std::string> resolved;
    resolved.reserve(size());
    for (const std::string &path : paths_)
    {
        resolved.push_back(resolvePath(path));
    }
    if (paths_.empty())
    {
        for (const TrackMetadata &track : tracks_)
        {
            resolved.push_back(resolvePath(track.filepath));
        }
    }
    return resolved;
}

std::optional<Playlist> Playlist::fromPaths(const std::vector<std::string> &paths, const std::string &base_path)
{
    if (paths.empty())
    {
        std::cerr << "Error: Path list is empty" << std::endl;
        return std::nullopt;
    }

    return Playlist(paths, base_path);
}

namespace
{
// No real path is longer than this (PATH_MAX on Linux).
constexpr size_t kMaxPathLength = 4096;

// Prompts from a playlist file can be sent to an AI, which costs money by length
constexpr size_t kMaxCommentLength = 16384;

// Text playlists never contain NUL bytes; audio and other binary files almost
// always do within their first few bytes (WAV, MP3/ID3, FLAC and Ogg headers
// all have them).
bool LooksBinary(const std::string &content)
{
    return content.find('\0') != std::string::npos;
}

// How much of a playlist file is checked for binary data before the rest is
// read, so a large audio file passed by mistake is not read into memory.
constexpr size_t kBinaryProbeSize = 8192;

// The comments that say how a playlist was made
constexpr std::string_view kPromptComment = "# Prompt: ";
constexpr std::string_view kReasonComment = "# Reason: ";

// A comment line; empty if there is nothing to say
std::string Comment(std::string_view kind, const std::string &text)
{
    // SafeText keeps it on one line, so that the rest can't be taken for a path
    const std::string line = SafeText(text);
    return line.find_first_not_of(' ') == std::string::npos ? "" : std::string(kind) + line + "\n";
}
} // namespace

std::optional<Playlist> Playlist::fromText(const std::string &content,
                                           const std::string &base_path,
                                           const std::string &source_name)
{
    if (LooksBinary(content))
    {
        std::cerr << "Error: " << SafeText(source_name)
                  << " is not a playlist: it contains binary data (is it an audio file?).\n"
                  << "A playlist is a text file with one audio file path per line. "
                  << "To play a single file, use --file <path>." << std::endl;
        return std::nullopt;
    }

    std::vector<std::string> paths;
    std::vector<std::string> prompts;
    std::vector<std::string> reasons;
    std::string reason; // of the next path
    // Windows programs often start a text file with a UTF-8 byte order mark
    const std::string byte_order_mark = "\xEF\xBB\xBF";
    std::istringstream stream(
        content.starts_with(byte_order_mark) ? content.substr(byte_order_mark.size()) : content);
    std::string line;
    size_t line_number = 0;
    while (std::getline(stream, line))
    {
        ++line_number;

        // Trim whitespace
        line.erase(0, line.find_first_not_of(" \t\r\n"));
        line.erase(line.find_last_not_of(" \t\r\n") + 1);

        // Skip empty lines and comments
        if (line.empty() || line[0] == '#')
        {
            if (line.starts_with(kPromptComment) && line.size() <= kMaxCommentLength)
            {
                prompts.push_back(SafeText(line.substr(kPromptComment.size())));
            }
            else if (line.starts_with(kReasonComment) && line.size() <= kMaxCommentLength)
            {
                reason = SafeText(line.substr(kReasonComment.size()));
            }
            continue;
        }

        if (line.size() > kMaxPathLength)
        {
            reason.clear();
            std::cerr << "Warning: " << SafeText(source_name) << " line " << line_number
                      << " is too long to be a file path (" << line.size()
                      << " bytes); skipping it" << std::endl;
            continue;
        }

        paths.push_back(line);
        reasons.push_back(std::exchange(reason, ""));
    }

    if (paths.empty())
    {
        std::cerr << "Error: Playlist contains no valid paths" << std::endl;
        return std::nullopt;
    }

    std::optional<Playlist> playlist = fromPaths(paths, base_path);
    if (playlist)
    {
        playlist->prompts_ = std::move(prompts);
        playlist->reasons_ = std::move(reasons);
    }
    return playlist;
}

std::optional<Playlist> Playlist::fromTextFile(const std::string &filepath)
{
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open())
    {
        std::cerr << "Error: Could not open playlist file: " << SafeText(filepath) << std::endl;
        return std::nullopt;
    }

    std::string content(kBinaryProbeSize, '\0');
    file.read(content.data(), static_cast<std::streamsize>(content.size()));
    content.resize(static_cast<size_t>(file.gcount()));
    if (!LooksBinary(content))
    {
        std::stringstream rest;
        rest << file.rdbuf();
        content += rest.str();
    }

    // Store base directory for relative path resolution
    namespace fs = std::filesystem;
    std::string base_dir = fs::path(filepath).parent_path().string();

    return fromText(content, base_dir, filepath);
}

std::optional<Playlist> Playlist::fromFile(const std::string &filepath)
{
    std::error_code ec;
    if (std::filesystem::is_directory(filepath, ec))
    {
        std::cerr << "Error: " << SafeText(filepath) << " is a folder, not a playlist file."
                  << " Make a playlist of it with: vibe-playlist --directory " << SafeText(filepath)
                  << std::endl;
        return std::nullopt;
    }

    std::ifstream file(filepath);
    if (!file.is_open())
    {
        std::cerr << "Error: Could not open playlist file: " << SafeText(filepath) << std::endl;
        return std::nullopt;
    }

    // Text format (only format supported)
    file.close();
    return fromTextFile(filepath);
}

namespace
{
// A path with a line break can't be written to a line-based playlist: it would
// read back as two paths. Such files are left out, with a warning.
bool FitsOnOneLine(const std::string &path)
{
    if (path.find_first_of("\n\r") == std::string::npos)
    {
        return true;
    }
    std::cerr << "Warning: Leaving out a file whose name contains a line break: " << SafeText(path)
              << std::endl;
    return false;
}

// Writes paths relative to a folder, or as they are if it is empty
class PathWriter
{
public:
    explicit PathWriter(const std::string &folder) : relative_(!folder.empty()), folder_(folder)
    {
        if (relative_)
        {
            std::error_code ec;
            real_folder_ = std::filesystem::canonical(folder_, ec);
            if (ec)
            {
                real_folder_ = std::filesystem::absolute(folder_).lexically_normal();
            }
        }
    }

    std::string operator()(const std::string &path) const
    {
        if (!relative_)
        {
            return path;
        }
        std::string relative = relativePath(path);
        // At the start of a line, these would be a comment, the home folder, or
        // space to ignore
        if (relative.find_first_of("#~ \t") == 0)
        {
            relative.insert(0, "./");
        }
        return relative;
    }

private:
    std::string relativePath(const std::string &path) const
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path track = fs::absolute(path);
        // Inside the folder, keep to the path as it is known
        const fs::path inside = track.lexically_relative(fs::absolute(folder_).lexically_normal());
        if (!inside.empty() && *inside.begin() != ".." && fs::equivalent(folder_ / inside, track, ec))
        {
            return inside.string();
        }
        // ".." is the folder that really contains this one, which is another one than
        // the path says if there are symbolic links in it
        const fs::path real_track = fs::weakly_canonical(track.parent_path(), ec) / track.filename();
        return (ec ? track : real_track).lexically_relative(real_folder_).string();
    }

    bool relative_;
    std::filesystem::path folder_;
    std::filesystem::path real_folder_;
};
} // namespace

std::string Playlist::toText(const std::string &relative_to) const
{
    const PathWriter write_path(relative_to);
    std::ostringstream output;

    // If we have paths, use those (new format)
    if (!paths_.empty())
    {
        for (const auto &path : paths_)
        {
            // Resolve to absolute path
            const std::string resolved = resolvePath(path);
            if (FitsOnOneLine(resolved))
            {
                output << write_path(resolved) << "\n";
            }
        }
    }
    else if (!tracks_.empty())
    {
        // If we have tracks, extract paths (for backward compatibility)
        for (const auto &track : tracks_)
        {
            if (FitsOnOneLine(track.filepath))
            {
                output << write_path(track.filepath) << "\n";
            }
        }
    }

    return output.str();
}

std::string Playlist::toM3u(const std::string &relative_to) const
{
    const PathWriter write_path(relative_to);
    std::ostringstream output;

    // M3U header
    output << "#EXTM3U\n";
    for (const std::string &prompt : prompts_)
    {
        output << Comment(kPromptComment, prompt);
    }

    // If we have tracks with metadata, use extended M3U format
    if (!tracks_.empty())
    {
        for (const auto &track : tracks_)
        {
            if (!FitsOnOneLine(track.filepath))
            {
                continue;
            }

            // Calculate duration in seconds
            int duration_seconds = static_cast<int>(track.duration_ms / 1000);

            // Build display name: "Artist - Title" or just title or filename
            std::string display_name;
            if (track.artist.has_value() && track.title.has_value())
            {
                display_name = track.artist.value() + " - " + track.title.value();
            }
            else if (track.title.has_value())
            {
                display_name = track.title.value();
            }
            else
            {
                display_name = track.filename;
            }

            // Before the EXTINF line, as some players expect the path right after that
            output << Comment(kReasonComment, track.reason);

            // Write EXTINF line: #EXTINF:duration,display name (kept to one line)
            output << "#EXTINF:" << duration_seconds << "," << SafeText(display_name) << "\n";

            // Write file path
            output << write_path(track.filepath) << "\n";
        }
    }
    else if (!paths_.empty())
    {
        // If we only have paths (no metadata), write simple M3U format
        for (const auto &path : paths_)
        {
            const std::string resolved = resolvePath(path);
            if (!FitsOnOneLine(resolved))
            {
                continue;
            }
            // Write EXTINF with -1 (unknown duration)
            output << "#EXTINF:-1,\n";
            // Write resolved path
            output << write_path(resolved) << "\n";
        }
    }

    return output.str();
}

bool Playlist::saveToFile(const std::string &filepath, PlaylistFormat format, bool relative_paths) const
{
    std::ofstream file(filepath);
    if (!file.is_open())
    {
        std::cerr << "Error: Could not open file for writing: " << SafeText(filepath) << std::endl;
        return false;
    }

    std::string relative_to;
    if (relative_paths)
    {
        const std::filesystem::path folder = std::filesystem::path(filepath).parent_path();
        relative_to = folder.empty() ? "." : folder.string();
    }
    if (format == PlaylistFormat::M3U)
    {
        file << toM3u(relative_to);
    }
    else
    {
        file << toText(relative_to);
    }
    // A full disk, for example, only shows up when the data is written out
    if (!file.flush())
    {
        std::cerr << "Error: Could not write " << SafeText(filepath) << std::endl;
        return false;
    }
    return true;
}

const TrackMetadata &Playlist::current() const
{
    return tracks_[currentIndex()];
}

const std::string &Playlist::currentPath() const
{
    if (!paths_.empty())
    {
        return paths_[currentIndex()];
    }
    // Fallback to filepath from metadata
    static std::string empty_path;
    if (!tracks_.empty() && currentIndex() < tracks_.size())
    {
        return tracks_[currentIndex()].filepath;
    }
    return empty_path;
}

bool Playlist::advance()
{
    if (hasNext())
    {
        position_++;
        return true;
    }
    return false;
}

bool Playlist::previous()
{
    if (hasPrevious())
    {
        position_--;
        return true;
    }
    return false;
}

bool Playlist::hasPrevious() const
{
    return position_ > 0;
}

bool Playlist::hasNext() const
{
    return position_ + 1 < size();
}

size_t Playlist::size() const
{
    return !paths_.empty() ? paths_.size() : tracks_.size();
}

size_t Playlist::indexAt(size_t position) const
{
    return order_.empty() ? position : order_[position];
}

size_t Playlist::currentIndex() const
{
    return indexAt(position_);
}

std::optional<size_t> Playlist::nextIndex() const
{
    return hasNext() ? std::optional(indexAt(position_ + 1)) : std::nullopt;
}

std::optional<size_t> Playlist::previousIndex() const
{
    return hasPrevious() ? std::optional(indexAt(position_ - 1)) : std::nullopt;
}

size_t Playlist::firstIndex() const
{
    return indexAt(0);
}

void Playlist::setIndex(size_t index)
{
    if (index < size())
    {
        position_ = order_.empty()
                        ? index
                        : static_cast<size_t>(std::ranges::find(order_, index) - order_.begin());
    }
}

void Playlist::reset()
{
    position_ = 0;
}

void Playlist::setShuffle(bool shuffle)
{
    const size_t current = currentIndex();
    order_.clear();
    position_ = current;
    if (!shuffle || size() == 0)
    {
        return;
    }

    order_.resize(size());
    std::iota(order_.begin(), order_.end(), size_t{0});
    std::swap(order_.front(), order_[current]);
    std::mt19937 random(std::random_device{}());
    std::shuffle(order_.begin() + 1, order_.end(), random);
    position_ = 0;
}

void Playlist::setPlayOrder(const std::vector<size_t> &order)
{
    std::vector<size_t> sorted = order;
    std::ranges::sort(sorted);
    for (size_t i = 0; i < sorted.size(); ++i)
    {
        if (sorted[i] != i)
        {
            return;
        }
    }
    if (!order.empty() && order.size() != size())
    {
        return;
    }
    const size_t current = currentIndex();
    order_ = order;
    setIndex(current);
}

void Playlist::bringForward(size_t index)
{
    if (order_.empty() || index >= size() || index == currentIndex())
    {
        return;
    }
    const size_t current = currentIndex();
    std::erase(order_, index);
    setIndex(current); // It moves if the track was before it
    order_.insert(order_.begin() + static_cast<std::ptrdiff_t>(position_) + 1, index);
}

void Playlist::prepend(const TrackMetadata &track)
{
    tracks_.insert(tracks_.begin(), track);
    if (!paths_.empty())
    {
        paths_.insert(paths_.begin(), track.filepath);
    }
    if (!reasons_.empty())
    {
        reasons_.insert(reasons_.begin(), track.reason);
    }
    order_.clear();
    position_ = 0;
}

void Playlist::remove(size_t index)
{
    if (index >= size())
    {
        return;
    }
    const auto erase = [index](auto &list)
    {
        if (index < list.size())
        {
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(index));
        }
    };
    const size_t position =
        order_.empty() ? index : static_cast<size_t>(std::ranges::find(order_, index) - order_.begin());
    erase(tracks_);
    erase(paths_);
    erase(reasons_);
    std::erase(order_, index);
    for (size_t &other : order_)
    {
        other -= other > index ? 1 : 0;
    }
    position_ -= position < position_ ? 1 : 0;
    position_ = std::min(position_, size() - (empty() ? 0 : 1));
}

void Playlist::extractAllMetadata()
{
    // If we already have tracks, nothing to do
    if (!tracks_.empty())
    {
        return;
    }

    // Extract metadata from all paths
    if (!paths_.empty())
    {
        tracks_.clear();
        tracks_.reserve(paths_.size());

        for (size_t i = 0; i < paths_.size(); ++i)
        {
            std::string resolved_path = resolvePath(paths_[i]);
            auto metadata = MetadataExtractor::extract(resolved_path, false);

            if (metadata)
            {
                tracks_.push_back(*metadata);
            }
            else
            {
                // Create minimal metadata with just filepath
                TrackMetadata minimal;
                minimal.filepath = resolved_path;

                namespace fs = std::filesystem;
                fs::path p(resolved_path);
                minimal.filename = SafeText(p.filename().string());
                minimal.title = SafeText(p.stem().string());
                minimal.duration_ms = 0;
                minimal.file_mtime = 0;

                tracks_.push_back(minimal);
            }
            tracks_.back().reason = i < reasons_.size() ? reasons_[i] : "";
        }
    }
}
