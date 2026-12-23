#include "metadata.h"
#include "text_util.h"

#include <fileref.h>
#include <tag.h>
#include <tpropertymap.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sys/stat.h>

using json = nlohmann::json;

// Kept as a local name so existing callers read the same
static std::string sanitizeUtf8(const std::string &input)
{
    return SanitizeUtf8(input);
}

nlohmann::json TrackMetadata::toJson() const
{
    json j;
    j["filepath"] = filepath;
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
        // Cleaned again on load: caches written by older versions kept control characters
        metadata.filename = SafeText(j.at("filename").get<std::string>());

        if (!j["title"].is_null())
        {
            metadata.title = SafeText(j["title"].get<std::string>());
        }
        if (!j["artist"].is_null())
        {
            metadata.artist = SafeText(j["artist"].get<std::string>());
        }
        if (!j["album"].is_null())
        {
            metadata.album = SafeText(j["album"].get<std::string>());
        }
        if (!j["genre"].is_null())
        {
            metadata.genre = SafeText(j["genre"].get<std::string>());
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

    // Sanitize filepath early to ensure all derived strings are clean
    std::string clean_filepath = sanitizeUtf8(filepath);

    TagLib::FileRef file(filepath.c_str());

    TrackMetadata metadata;
    metadata.filepath = clean_filepath;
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
    bool verbose)
{
    namespace fs = std::filesystem;

    std::vector<TrackMetadata> results;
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

        try
        {
            auto metadata = extract(entry.path().string(), verbose);
            if (metadata)
            {
                results.push_back(*metadata);
            }
        }
        catch (const std::exception &e)
        {
            spdlog::warn("Skipping {}: {}", entry.path().string(), e.what());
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
        return static_cast<int64_t>(st.st_mtime);
    }
    return 0;
}
