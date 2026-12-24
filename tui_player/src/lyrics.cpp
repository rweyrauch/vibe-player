/*
 * vibe-player
 * tui_player/src/lyrics.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "lyrics.h"
#include "text_util.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <spdlog/spdlog.h>

#include <fileref.h>
#include <tpropertymap.h>
#include <mpeg/mpegfile.h>
#include <mpeg/id3v2/id3v2tag.h>
#include <mpeg/id3v2/frames/synchronizedlyricsframe.h>

namespace fs = std::filesystem;

namespace
{
    std::string trim(const std::string &s)
    {
        const char *ws = " \t\r\n";
        size_t start = s.find_first_not_of(ws);
        if (start == std::string::npos)
            return "";
        size_t end = s.find_last_not_of(ws);
        return s.substr(start, end - start + 1);
    }

    // Parses "mm:ss", "mm:ss.x", "mm:ss.xx" or "mm:ss.xxx" (also with ':' before
    // the fraction, as some files use). Returns -1 if it isn't a timestamp.
    int64_t parseTimestamp(const std::string &s)
    {
        size_t colon = s.find(':');
        if (colon == std::string::npos || colon == 0)
            return -1;
        std::string min_part = s.substr(0, colon);
        std::string rest = s.substr(colon + 1);

        size_t frac_pos = rest.find_first_of(".:");
        std::string sec_part = rest.substr(0, frac_pos);
        std::string frac_part = frac_pos == std::string::npos ? "" : rest.substr(frac_pos + 1);

        auto all_digits = [](const std::string &v)
        {
            return !v.empty() && std::all_of(v.begin(), v.end(), [](unsigned char c)
                                             { return std::isdigit(c); });
        };
        // At most 5 digits of minutes (over two months), so the arithmetic
        // below can't overflow and std::stoll can't throw
        if (!all_digits(min_part) || min_part.size() > 5 || !all_digits(sec_part) || sec_part.size() > 2 ||
            (!frac_part.empty() && (!all_digits(frac_part) || frac_part.size() > 3)))
        {
            return -1;
        }

        int64_t ms = std::stoll(min_part) * 60000 + std::stoll(sec_part) * 1000;
        if (!frac_part.empty())
        {
            // ".5" = 500 ms, ".05" = 50 ms, ".005" = 5 ms
            std::string padded = frac_part + std::string(3 - frac_part.size(), '0');
            ms += std::stoll(padded);
        }
        return ms;
    }

    // Removes inline word timings such as <00:12.34> (enhanced LRC)
    std::string stripWordTimings(const std::string &text)
    {
        std::string out;
        size_t i = 0;
        while (i < text.size())
        {
            if (text[i] == '<')
            {
                size_t close = text.find('>', i);
                if (close != std::string::npos && parseTimestamp(text.substr(i + 1, close - i - 1)) >= 0)
                {
                    i = close + 1;
                    continue;
                }
            }
            out += text[i++];
        }
        return out;
    }

    // Turns the line endings of Windows (CR LF) and old Mac programs (CR alone,
    // still found in lyrics tags) into LF
    std::string normalizeLineEndings(const std::string &text)
    {
        std::string out;
        out.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] != '\r')
                out += text[i];
            else if (i + 1 == text.size() || text[i + 1] != '\n')
                out += '\n';
        }
        return out;
    }

    std::optional<std::string> readFile(const fs::path &path)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return std::nullopt;
        std::ostringstream ss;
        ss << in.rdbuf();
        std::string data = ss.str();
        // Skip a UTF-8 byte order mark
        if (data.starts_with("\xEF\xBB\xBF"))
            data.erase(0, 3);
        return data;
    }

    // foo.mp3 -> foo.lrc, also matching .LRC
    std::optional<Lyrics> fromSidecar(const fs::path &audio)
    {
        for (const char *ext : {".lrc", ".LRC", ".Lrc"})
        {
            fs::path candidate = audio;
            candidate.replace_extension(ext);
            std::error_code ec;
            if (!fs::is_regular_file(candidate, ec))
                continue;
            if (auto text = readFile(candidate))
            {
                if (auto lyrics = ParseLrc(*text))
                {
                    lyrics->source = ".lrc file";
                    spdlog::debug("Lyrics: loaded {}", candidate.string());
                    return lyrics;
                }
            }
        }
        return std::nullopt;
    }

    std::optional<Lyrics> fromSylt(const fs::path &audio)
    {
        std::string ext = audio.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (ext != ".mp3")
            return std::nullopt;

        TagLib::MPEG::File file(audio.c_str());
        if (!file.isValid() || !file.ID3v2Tag())
            return std::nullopt;

        for (auto *frame : file.ID3v2Tag()->frameList("SYLT"))
        {
            auto *sylt = dynamic_cast<TagLib::ID3v2::SynchronizedLyricsFrame *>(frame);
            if (!sylt || sylt->timestampFormat() != TagLib::ID3v2::SynchronizedLyricsFrame::AbsoluteMilliseconds)
                continue; // MPEG-frame timestamps would need the frame rate; skip them

            Lyrics lyrics;
            lyrics.synced = true;
            lyrics.source = "embedded SYLT tag";
            for (const auto &entry : sylt->synchedText())
            {
                lyrics.lines.push_back({static_cast<int64_t>(entry.time), trim(entry.text.to8Bit(true))});
            }
            if (lyrics.lines.empty())
                continue;
            std::stable_sort(lyrics.lines.begin(), lyrics.lines.end(),
                             [](const LyricLine &a, const LyricLine &b)
                             { return a.time_ms < b.time_ms; });
            return lyrics;
        }
        return std::nullopt;
    }

    std::optional<Lyrics> fromTags(const fs::path &audio)
    {
        TagLib::FileRef ref(audio.c_str());
        if (ref.isNull() || !ref.file())
            return std::nullopt;

        const TagLib::PropertyMap props = ref.file()->properties();
        for (const char *key : {"LYRICS", "UNSYNCEDLYRICS"})
        {
            if (!props.contains(key) || props[key].isEmpty())
                continue;
            std::string text = props[key].front().to8Bit(true);
            if (auto lyrics = ParseLrc(text))
            {
                lyrics->source = std::string("embedded ") + key + " tag";
                return lyrics;
            }
        }
        return std::nullopt;
    }
}

std::optional<Lyrics> ParseLrc(const std::string &text)
{
    std::vector<LyricLine> timed;
    std::vector<std::string> plain;
    int64_t offset_ms = 0;

    std::istringstream in(normalizeLineEndings(text));
    std::string raw;
    while (std::getline(in, raw))
    {
        std::string line = trim(raw);
        if (line.empty())
        {
            plain.emplace_back();
            continue;
        }

        // Collect leading [..] groups: timestamps, or a single [tag:value]
        std::vector<int64_t> stamps;
        size_t pos = 0;
        bool is_tag = false;
        while (pos < line.size() && line[pos] == '[')
        {
            size_t close = line.find(']', pos);
            if (close == std::string::npos)
                break;
            std::string inside = line.substr(pos + 1, close - pos - 1);
            int64_t t = parseTimestamp(inside);
            if (t >= 0)
            {
                stamps.push_back(t);
                pos = close + 1;
                continue;
            }
            // [offset:+500] shifts all timestamps; other tags ([ar:], [ti:], ...) are ignored
            if (stamps.empty())
            {
                std::string lower = inside;
                std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
                if (lower.starts_with("offset:"))
                {
                    try
                    {
                        // Clamped to a day either way, so applying it can't overflow
                        constexpr int64_t kMaxOffsetMs = 24LL * 60 * 60 * 1000;
                        offset_ms = std::clamp<int64_t>(std::stoll(trim(inside.substr(7))), -kMaxOffsetMs,
                                                        kMaxOffsetMs);
                    }
                    catch (const std::exception &e)
                    {
                        spdlog::debug("Ignoring the lyrics offset tag: {}", e.what());
                    }
                }
                is_tag = inside.find(':') != std::string::npos;
            }
            break;
        }

        if (is_tag && stamps.empty())
            continue;

        std::string lyric = trim(stripWordTimings(line.substr(pos)));
        if (stamps.empty())
        {
            plain.push_back(lyric);
        }
        else
        {
            for (int64_t t : stamps)
                timed.push_back({t, lyric});
        }
    }

    Lyrics lyrics;
    if (!timed.empty())
    {
        // Positive offset makes lyrics appear sooner (LRC convention)
        for (auto &l : timed)
            l.time_ms = std::max<int64_t>(0, l.time_ms - offset_ms);
        std::stable_sort(timed.begin(), timed.end(),
                         [](const LyricLine &a, const LyricLine &b)
                         { return a.time_ms < b.time_ms; });
        lyrics.synced = true;
        lyrics.lines = std::move(timed);
        return lyrics;
    }

    // Unsynced: drop leading/trailing blank lines
    while (!plain.empty() && plain.front().empty())
        plain.erase(plain.begin());
    while (!plain.empty() && plain.back().empty())
        plain.pop_back();
    if (plain.empty())
        return std::nullopt;
    for (auto &p : plain)
        lyrics.lines.push_back({0, p});
    return lyrics;
}

std::optional<Lyrics> LoadLyrics(const std::string &audio_path)
{
    const fs::path audio(audio_path);

    // Lyrics come from files and tags anyone could have written: keep escape
    // sequences and other control characters off the screen
    auto clean = [](Lyrics lyrics)
    {
        for (auto &line : lyrics.lines)
            line.text = SafeText(line.text);
        return lyrics;
    };

    try
    {
        if (auto l = fromSidecar(audio))
            return clean(std::move(*l));
        if (auto l = fromSylt(audio))
            return clean(std::move(*l));
        if (auto l = fromTags(audio))
            return clean(std::move(*l));
    }
    catch (const std::exception &e)
    {
        spdlog::warn("Lyrics: error reading {}: {}", SafeText(audio_path), e.what());
    }
    spdlog::debug("Lyrics: none found for {}", SafeText(audio_path));
    return std::nullopt;
}

int CurrentLyricLine(const Lyrics &lyrics, int64_t position_ms)
{
    if (!lyrics.synced || lyrics.lines.empty())
        return -1;
    auto it = std::upper_bound(lyrics.lines.begin(), lyrics.lines.end(), position_ms,
                               [](int64_t pos, const LyricLine &l)
                               { return pos < l.time_ms; });
    return static_cast<int>(it - lyrics.lines.begin()) - 1;
}
