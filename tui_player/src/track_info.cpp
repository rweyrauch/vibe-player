/*
 * vibe-player
 * tui_player/src/track_info.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "track_info.h"
#include "text_util.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>

#include <fileref.h>
#include <flac/flacproperties.h>
#include <riff/wav/wavproperties.h>
#include <tpropertymap.h>

namespace fs = std::filesystem;

namespace
{
    // All values of a tag, separated by commas; empty if there are none
    std::string TagText(const TagLib::PropertyMap &tags, const char *key)
    {
        const auto it = tags.find(key);
        return it == tags.end() ? "" : SafeText(it->second.toString(", ").to8Bit(true));
    }

    // The number a tag starts with ("5" and "05/17" are both 5), or 0
    int LeadingNumber(const std::string &text)
    {
        int number = 0;
        for (size_t i = 0; i < text.size() && i < 6 && std::isdigit(static_cast<unsigned char>(text[i])); ++i)
        {
            number = number * 10 + (text[i] - '0');
        }
        return number;
    }

    // A track or disc number, and how many there are: from "5/17", or from a
    // separate tag, which goes by two names
    struct Position
    {
        int number = 0;
        int total = 0;

        std::string text() const
        {
            return std::to_string(number) + (total >= number ? " of " + std::to_string(total) : "");
        }
    };

    Position ReadPosition(const TagLib::PropertyMap &tags, const char *key, const char *total_key,
                          const char *other_total_key)
    {
        const std::string value = TagText(tags, key);
        Position position;
        position.number = LeadingNumber(value);
        const size_t slash = value.find('/');
        if (slash != std::string::npos)
            position.total = LeadingNumber(value.substr(slash + 1));
        if (position.total == 0)
            position.total = LeadingNumber(TagText(tags, total_key));
        if (position.total == 0)
            position.total = LeadingNumber(TagText(tags, other_total_key));
        return position;
    }

    std::string AlbumPosition(const TagLib::PropertyMap &tags)
    {
        const Position track = ReadPosition(tags, "TRACKNUMBER", "TRACKTOTAL", "TOTALTRACKS");
        const Position disc = ReadPosition(tags, "DISCNUMBER", "DISCTOTAL", "TOTALDISCS");
        std::string text = track.number > 0 ? track.text() : "";
        // The only disc is not worth a mention
        if (disc.number > 1 || (disc.number == 1 && disc.total > 1))
        {
            text += (text.empty() ? "disc " : ", disc ") + disc.text();
        }
        return text;
    }

    std::string ReleaseYear(const TagLib::PropertyMap &tags)
    {
        const int year = LeadingNumber(TagText(tags, "DATE").substr(0, 4));
        int original = LeadingNumber(TagText(tags, "ORIGINALDATE").substr(0, 4));
        if (original == 0)
            original = LeadingNumber(TagText(tags, "ORIGINALYEAR").substr(0, 4));
        if (year == 0)
            return original > 0 ? std::to_string(original) : "";
        std::string text = std::to_string(year);
        if (original > 0 && original != year)
            text += " (first released " + std::to_string(original) + ")";
        return text;
    }

    std::string FormatName(const fs::path &path)
    {
        std::string ext = SafeText(path.extension().string());
        if (!ext.empty())
            ext.erase(0, 1);
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return ext == "OGG" ? "Ogg Vorbis" : ext;
    }

    // For example "FLAC, 16-bit, 44.1 kHz, stereo, 887 kbps"
    std::string AudioFormat(const fs::path &path, const TagLib::AudioProperties *audio)
    {
        std::string text = FormatName(path);
        const auto add = [&text](const std::string &part) { text += (text.empty() ? "" : ", ") + part; };
        if (!audio)
            return text;

        int bits = 0;
        if (const auto *flac = dynamic_cast<const TagLib::FLAC::Properties *>(audio))
            bits = flac->bitsPerSample();
        else if (const auto *wav = dynamic_cast<const TagLib::RIFF::WAV::Properties *>(audio))
            bits = wav->bitsPerSample();
        if (bits > 0)
            add(std::to_string(bits) + "-bit");

        if (audio->sampleRate() > 0)
        {
            char rate[32];
            snprintf(rate, sizeof(rate), "%g kHz", audio->sampleRate() / 1000.0);
            add(rate);
        }
        if (audio->channels() == 1)
            add("mono");
        else if (audio->channels() == 2)
            add("stereo");
        else if (audio->channels() > 2)
            add(std::to_string(audio->channels()) + " channels");
        if (audio->bitrate() > 0)
            add(std::to_string(audio->bitrate()) + " kbps");
        return text;
    }

    std::string FileSize(const fs::path &path)
    {
        std::error_code ec;
        const std::uintmax_t bytes = fs::file_size(path, ec);
        if (ec)
            return "";
        char text[32];
        if (bytes < 1'000'000)
            snprintf(text, sizeof(text), "%.0f kB", static_cast<double>(bytes) / 1e3);
        else
            snprintf(text, sizeof(text), "%.1f MB", static_cast<double>(bytes) / 1e6);
        return text;
    }
} // namespace

std::vector<InfoEntry> LoadTrackInfo(const TrackMetadata &track)
{
    std::vector<InfoEntry> info;
    const auto add = [&info](const char *label, const std::string &value)
    {
        if (!value.empty())
            info.push_back({label, value});
    };

    std::error_code ec;
    fs::path path = fs::absolute(track.filepath, ec).lexically_normal();
    if (ec)
        path = track.filepath;

    add("File", SafeText(path.filename().string()));

    const TagLib::FileRef file(track.filepath.c_str());
    if (!file.isNull())
    {
        const TagLib::PropertyMap tags = file.properties();
        const std::string album_artist = TagText(tags, "ALBUMARTIST");
        if (album_artist != track.artist.value_or(""))
            add("Album artist", album_artist);
        add("Album track", AlbumPosition(tags));
        add("Released", ReleaseYear(tags));
        add("Genre", TagText(tags, "GENRE"));
        add("Composer", TagText(tags, "COMPOSER"));
        add("Format", AudioFormat(path, file.audioProperties()));
    }
    add("Size", FileSize(path));
    add("Folder", SafeText(path.parent_path().string()));
    return info;
}

std::vector<std::string> WrapWhole(const std::string &text, size_t width)
{
    const std::string valid = SanitizeUtf8(text);
    std::vector<std::string> lines;
    std::string line;
    size_t break_at = 0; // where line can be split: after its last space or slash
    for (size_t i = 0; i < valid.size();)
    {
        // One character: a lead byte and its continuation bytes
        size_t end = i + 1;
        while (end < valid.size() && (static_cast<unsigned char>(valid[end]) & 0xC0) == 0x80)
            ++end;
        const std::string character = valid.substr(i, end - i);
        i = end;

        if (!line.empty() && DisplayWidth(line + character) > width)
        {
            if (character == " ")
            {
                // The line break takes the place of the space
                lines.push_back(line);
                line.clear();
                break_at = 0;
                continue;
            }
            const size_t split = break_at > 0 ? break_at : line.size();
            lines.push_back(line.substr(0, split));
            line.erase(0, split);
            break_at = 0;
        }
        line += character;
        if (character == " " || character == "/")
            break_at = line.size();
    }
    if (!line.empty() || lines.empty())
        lines.push_back(line);
    return lines;
}
