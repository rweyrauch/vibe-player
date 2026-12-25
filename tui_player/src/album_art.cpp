/*
 * vibe-player
 * tui_player/src/album_art.cpp
 *
 * Finds the album art of a track, in the file itself or in its folder.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "album_art.h"
#include "text_util.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#include <spdlog/spdlog.h>

#include <mpeg/mpegfile.h>
#include <mpeg/id3v2/id3v2tag.h>
#include <mpeg/id3v2/id3v2frame.h>
#include <mpeg/id3v2/frames/attachedpictureframe.h>
#include <flac/flacfile.h>
#include <flac/flacpicture.h>
#include <ogg/vorbis/vorbisfile.h>
#include <ogg/xiphcomment.h>
#include <mp4/mp4file.h>
#include <mp4/mp4tag.h>
#include <mp4/mp4coverart.h>

namespace fs = std::filesystem;

namespace
{
// The picture in the track's tags; empty if there is none
std::vector<uint8_t> EmbeddedPicture(const std::string &audio_path)
{
    std::string ext = fs::path(audio_path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    std::vector<uint8_t> image_data;

    // FLAC and Ogg files share a picture format
    auto use_first_picture = [&](const TagLib::List<TagLib::FLAC::Picture *> &pictures)
    {
        if (!pictures.isEmpty())
        {
            const auto *picture = pictures.front();
            const auto data = picture->data();
            image_data.assign(data.data(), data.data() + data.size());
        }
    };

    // Try MP3/ID3v2
    if (ext == ".mp3")
    {
        TagLib::MPEG::File file(audio_path.c_str());
        if (file.isValid() && file.ID3v2Tag())
        {
            auto frameList = file.ID3v2Tag()->frameList("APIC");
            if (!frameList.isEmpty())
            {
                auto *frame = dynamic_cast<TagLib::ID3v2::AttachedPictureFrame *>(frameList.front());
                if (frame)
                {
                    auto picture = frame->picture();
                    image_data.assign(picture.data(), picture.data() + picture.size());
                }
            }
        }
    }
    // Try FLAC
    else if (ext == ".flac")
    {
        TagLib::FLAC::File file(audio_path.c_str());
        if (file.isValid())
        {
            use_first_picture(file.pictureList());
        }
    }
    // Try Ogg Vorbis
    else if (ext == ".ogg")
    {
        TagLib::Ogg::Vorbis::File file(audio_path.c_str());
        if (file.isValid() && file.tag())
        {
            use_first_picture(file.tag()->pictureList());
        }
    }
    // Try MP4/M4A
    else if (ext == ".m4a" || ext == ".mp4")
    {
        TagLib::MP4::File file(audio_path.c_str());
        if (file.isValid() && file.tag())
        {
            auto itemMap = file.tag()->itemMap();
            if (itemMap.contains("covr"))
            {
                auto coverList = itemMap["covr"].toCoverArtList();
                if (!coverList.isEmpty())
                {
                    const auto &cover = coverList.front();
                    auto data = cover.data();
                    image_data.assign(data.data(), data.data() + data.size());
                }
            }
        }
    }

    return image_data;
}

// Empty if it can't be read or is too large to be a cover
std::vector<uint8_t> ReadImageFile(const std::string &path)
{
    constexpr uintmax_t kMostBytes = 50'000'000;
    std::error_code ec;
    const uintmax_t size = fs::file_size(path, ec);
    if (ec || size > kMostBytes)
    {
        return {};
    }
    std::vector<uint8_t> data(size);
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size));
    data.resize(static_cast<size_t>(std::max<std::streamsize>(0, in.gcount())));
    return data;
}

std::optional<Image> Decode(const std::vector<uint8_t> &data, const std::string &path)
{
    std::string problem;
    std::optional<Image> image = DecodeImage(data, problem);
    if (!image)
    {
        spdlog::warn("Can't show the album art of {}: {}", SafeText(path), SafeText(problem));
        return std::nullopt;
    }
    // It is never drawn larger than this, and scaling it down each time takes longer
    // the larger it is
    constexpr int kLongestSide = 1600;
    return ShrinkToFit(std::move(*image), kLongestSide);
}
} // namespace

std::vector<std::string> FindCoverFiles(const std::string &audio_path)
{
    // The most likely first
    constexpr std::array<std::string_view, 5> kNames = {"cover", "folder", "front", "album", "albumart"};
    constexpr std::array<std::string_view, 4> kTypes = {".jpg", ".jpeg", ".png", ".webp"};

    const fs::path folder = fs::path(audio_path).parent_path();
    std::vector<std::tuple<size_t, size_t, std::string>> found;
    std::error_code ec;
    for (fs::directory_iterator file(folder.empty() ? fs::path(".") : folder, ec), end; !ec && file != end; file.increment(ec))
    {
        std::string name = file->path().filename().string();
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const size_t dot = std::min(name.rfind('.'), name.size());
        const auto *const base = std::ranges::find(kNames, std::string_view(name).substr(0, dot));
        const auto *const type = std::ranges::find(kTypes, std::string_view(name).substr(dot));
        std::error_code not_a_file;
        if (base != kNames.end() && type != kTypes.end() && file->is_regular_file(not_a_file))
        {
            found.emplace_back(base - kNames.begin(), type - kTypes.begin(), file->path().string());
        }
    }
    std::ranges::sort(found);

    std::vector<std::string> paths;
    paths.reserve(found.size());
    for (auto &[base, type, path] : found)
    {
        paths.push_back(std::move(path));
    }
    return paths;
}

std::optional<Image> LoadAlbumArt(const std::string &audio_path)
{
    if (const std::vector<uint8_t> embedded = EmbeddedPicture(audio_path); !embedded.empty())
    {
        if (std::optional<Image> image = Decode(embedded, audio_path))
        {
            return image;
        }
    }
    for (const std::string &path : FindCoverFiles(audio_path))
    {
        const std::vector<uint8_t> data = ReadImageFile(path);
        if (data.empty())
        {
            spdlog::warn("Can't show the album art of {}: it is empty, too large or can't be read", SafeText(path));
            continue;
        }
        if (std::optional<Image> image = Decode(data, path))
        {
            spdlog::debug("Album art from {}", SafeText(path));
            return image;
        }
    }
    return std::nullopt;
}
