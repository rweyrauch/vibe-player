#include "metadata.h"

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

// Sanitize string to ensure valid UTF-8
// Removes invalid UTF-8 sequences and overlong encodings
static std::string sanitizeUtf8(const std::string &input)
{
    std::string result;
    const unsigned char *bytes = reinterpret_cast<const unsigned char *>(input.data());
    size_t len = input.size();

    for (size_t i = 0; i < len;)
    {
        unsigned char c = bytes[i];

        // ASCII (single byte: 0x00-0x7F)
        if (c <= 0x7F)
        {
            result += static_cast<char>(c);
            i++;
        }
        // 2-byte sequence (0xC2-0xDF)
        // Note: 0xC0 and 0xC1 are invalid (overlong encodings)
        else if (c >= 0xC2 && c <= 0xDF)
        {
            if (i + 1 < len && (bytes[i + 1] & 0xC0) == 0x80)
            {
                result += static_cast<char>(bytes[i]);
                result += static_cast<char>(bytes[i + 1]);
                i += 2;
            }
            else
            {
                // Invalid sequence, skip
                i++;
            }
        }
        // 3-byte sequence (0xE0-0xEF)
        else if (c >= 0xE0 && c <= 0xEF)
        {
            if (i + 2 < len &&
                (bytes[i + 1] & 0xC0) == 0x80 &&
                (bytes[i + 2] & 0xC0) == 0x80)
            {

                // Check for overlong encodings
                if (c == 0xE0 && bytes[i + 1] < 0xA0)
                {
                    // Overlong encoding, skip
                    i++;
                }
                else
                {
                    result += static_cast<char>(bytes[i]);
                    result += static_cast<char>(bytes[i + 1]);
                    result += static_cast<char>(bytes[i + 2]);
                    i += 3;
                }
            }
            else
            {
                // Invalid sequence, skip
                i++;
            }
        }
        // 4-byte sequence (0xF0-0xF4)
        // Note: 0xF5-0xFF are invalid
        else if (c >= 0xF0 && c <= 0xF4)
        {
            if (i + 3 < len &&
                (bytes[i + 1] & 0xC0) == 0x80 &&
                (bytes[i + 2] & 0xC0) == 0x80 &&
                (bytes[i + 3] & 0xC0) == 0x80)
            {

                // Check for overlong encodings and out-of-range values
                if (c == 0xF0 && bytes[i + 1] < 0x90)
                {
                    // Overlong encoding, skip
                    i++;
                }
                else if (c == 0xF4 && bytes[i + 1] > 0x8F)
                {
                    // Out of valid Unicode range, skip
                    i++;
                }
                else
                {
                    result += static_cast<char>(bytes[i]);
                    result += static_cast<char>(bytes[i + 1]);
                    result += static_cast<char>(bytes[i + 2]);
                    result += static_cast<char>(bytes[i + 3]);
                    i += 4;
                }
            }
            else
            {
                // Invalid sequence, skip
                i++;
            }
        }
        // Invalid UTF-8 start byte (0x80-0xBF, 0xC0-0xC1, 0xF5-0xFF)
        else
        {
            // Skip invalid byte
            i++;
        }
    }

    return result;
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
        metadata.filename = j.at("filename").get<std::string>();

        if (!j["title"].is_null())
        {
            metadata.title = j["title"].get<std::string>();
        }
        if (!j["artist"].is_null())
        {
            metadata.artist = j["artist"].get<std::string>();
        }
        if (!j["album"].is_null())
        {
            metadata.album = j["album"].get<std::string>();
        }
        if (!j["genre"].is_null())
        {
            metadata.genre = j["genre"].get<std::string>();
        }
        if (!j["year"].is_null())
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

std::optional<TrackMetadata> MetadataExtractor::extract(const std::string &filepath, bool verbose)
{
    namespace fs = std::filesystem;

    // Check if file exists
    if (!fs::exists(filepath))
    {
        return std::nullopt;
    }

    // Keep the real path (any bytes) so the file can be opened; strings derived
    // from it for display and for the AI backends are sanitized to UTF-8
    std::string clean_filepath = sanitizeUtf8(filepath);

    TagLib::FileRef file(filepath.c_str());

    TrackMetadata metadata;
    metadata.filepath = filepath;
    metadata.filename = sanitizeUtf8(fs::path(clean_filepath).filename().string());
    metadata.file_mtime = getFileModificationTime(filepath);

    if (file.isNull())
    {
        // File couldn't be opened, but use filename as fallback
        metadata.title = sanitizeUtf8(fs::path(clean_filepath).stem().string());
        metadata.duration_ms = 0;
        return std::nullopt;
    }

    // Extract tags
    if (file.tag())
    {
        TagLib::Tag *tag = file.tag();

        spdlog::info("Extracting metadata for file: {}", clean_filepath);

        auto titleStr = tag->title().to8Bit(true);
        if (!titleStr.empty())
        {
            spdlog::info("Title: {}", titleStr);
            metadata.title = sanitizeUtf8(titleStr);
        }

        auto artistStr = tag->artist().to8Bit(true);
        if (!artistStr.empty())
        {
            spdlog::info("Artist: {}", artistStr);
            metadata.artist = sanitizeUtf8(artistStr);
        }

        auto albumStr = tag->album().to8Bit(true);
        if (!albumStr.empty())
        {
            spdlog::info("Album: {}", albumStr);
            metadata.album = sanitizeUtf8(albumStr);
        }

        auto genreStr = tag->genre().to8Bit(true);
        if (!genreStr.empty())
        {
            metadata.genre = sanitizeUtf8(genreStr);
        }

        if (tag->year() > 0)
        {
            metadata.year = tag->year();
        }
    }

    // Fallback: if no title found, use filename
    if (!metadata.title)
    {
        metadata.title = sanitizeUtf8(fs::path(clean_filepath).stem().string());
    }

    // Get duration from audio properties
    if (file.audioProperties())
    {
        metadata.duration_ms = file.audioProperties()->lengthInMilliseconds();
    }
    else
    {
        metadata.duration_ms = 0;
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
        std::cerr << "Error: Directory does not exist: " << directory_path << std::endl;
        return results;
    }

    // skip_permission_denied (below) would skip an unreadable top folder silently,
    // so check that it can be opened first
    fs::directory_iterator probe(directory_path, ec);
    if (ec)
    {
        std::cerr << "Error: Cannot read directory " << directory_path << ": " << ec.message() << std::endl;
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
            spdlog::warn("Skipping {}: {}", path, e.what());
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
        std::cerr << "Warning: Scan of " << directory_path << " stopped early: " << ec.message() << std::endl;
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
    struct stat st;
    if (stat(filepath.c_str(), &st) == 0)
    {
        return static_cast<int64_t>(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
    }
    return 0;
}
