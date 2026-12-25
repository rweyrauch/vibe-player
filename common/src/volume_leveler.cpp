/*
 * vibe-player
 * common/src/volume_leveler.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "volume_leveler.h"
#include "fold_text.h"
#include "metadata.h"
#include "text_util.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <system_error>
#include <utility>

#include <spdlog/spdlog.h>

namespace
{
constexpr double kTarget = -18.0;     // LUFS, as ReplayGain 2 has it
constexpr double kMostBoost = 12.0;   // dB: more would mostly bring out noise
constexpr float kUnknownGain = 0.4F;  // -8 dB, about right for most music since the 1990s
constexpr size_t kLongestAlbum = 100; // tracks; more is a folder of loose songs

std::string DefaultCacheFile()
{
    const char *home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.cache/vibe-player/loudness";
}

bool HasAlbum(const TrackMetadata &track)
{
    const std::string name = FoldText(track.album.value_or(""));
    return !name.empty() && name != "unknown" && name != "unknown album";
}

bool SameAlbum(const TrackMetadata &a, const TrackMetadata &b)
{
    if (a.album != b.album)
    {
        return false;
    }
    // Two albums can have the same name. An album can have several artists, or a
    // folder for each disc, but hardly both.
    return (a.artist && a.artist == b.artist) ||
           std::filesystem::path(a.filepath).parent_path() == std::filesystem::path(b.filepath).parent_path();
}

// The track and those of the same album right before and after it in play order, the
// track itself first
std::vector<size_t> AlbumAround(const Playlist &playlist, size_t index)
{
    const std::vector<TrackMetadata> &tracks = playlist.tracks();
    if (!HasAlbum(tracks[index]))
    {
        return {index};
    }
    const std::vector<size_t> &order = playlist.playOrder();
    const auto track_at = [&order](size_t place) { return order.empty() ? place : order[place]; };
    const auto place = order.empty() ? index : static_cast<size_t>(std::ranges::find(order, index) - order.begin());

    std::vector<size_t> album = {index};
    for (size_t i = place + 1; i < tracks.size() && album.size() <= kLongestAlbum; ++i)
    {
        if (!SameAlbum(tracks[index], tracks[track_at(i)]))
        {
            break;
        }
        album.push_back(track_at(i));
    }
    for (size_t i = place; i > 0 && album.size() <= kLongestAlbum; --i)
    {
        if (!SameAlbum(tracks[index], tracks[track_at(i - 1)]))
        {
            break;
        }
        album.push_back(track_at(i - 1));
    }
    if (album.size() > kLongestAlbum)
    {
        album.resize(1);
    }
    return album;
}

float GainFor(double lufs, double peak)
{
    const double gain = std::pow(10.0, std::min(kTarget - lufs, kMostBoost) / 20.0);
    // Turned up further than this, the loudest moments would be distorted. That is no
    // reason to turn a track down: one click could make all of it too quiet.
    return static_cast<float>(std::min(gain, std::max(1.0, 1.0 / std::max(peak, 0.001))));
}
} // namespace

VolumeLeveler::VolumeLeveler(std::string cache_file)
    : cache_file_(cache_file.empty() ? DefaultCacheFile() : std::move(cache_file)),
      thread_([this](const std::stop_token &stop) { work(stop); })
{
}

VolumeLeveler::~VolumeLeveler()
{
    thread_.request_stop();
    const std::lock_guard<std::mutex> lock(mutex_);
    stop_measuring_.request_stop();
}

void VolumeLeveler::prepare(const Playlist &playlist, size_t index, std::optional<size_t> next)
{
    std::vector<size_t> tracks = AlbumAround(playlist, index);
    if (next)
    {
        const std::vector<size_t> after = AlbumAround(playlist, *next);
        tracks.insert(tracks.end(), after.begin(), after.end());
    }

    const std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> wanted;
    for (const size_t track : tracks)
    {
        const std::string &path = playlist.tracks()[track].filepath;
        if (!known_.contains(path) && std::ranges::find(wanted, path) == wanted.end())
        {
            wanted.push_back(path);
        }
    }
    if (wanted == wanted_)
    {
        return;
    }
    wanted_ = std::move(wanted);
    // A long file that isn't needed now shouldn't hold up the others
    if (!measuring_.empty() && std::ranges::find(wanted_, measuring_) == wanted_.end())
    {
        stop_measuring_.request_stop();
    }
    changed_.notify_all();
}

void VolumeLeveler::wait(std::chrono::milliseconds longest)
{
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait_for(lock, longest, [this] { return wanted_.empty(); });
}

float VolumeLeveler::gain(const Playlist &playlist, size_t index) const
{
    const std::vector<size_t> album = AlbumAround(playlist, index);
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto loudness_of = [&](size_t track) -> const Loudness *
    {
        const auto found = known_.find(playlist.tracks()[track].filepath);
        return found != known_.end() && found->second ? &*found->second : nullptr;
    };

    const Loudness *own = loudness_of(index);
    if (!own)
    {
        return kUnknownGain;
    }
    if (album.size() == 1)
    {
        return GainFor(own->lufs, own->peak);
    }
    if (own->album_lufs)
    {
        return GainFor(*own->album_lufs, own->album_peak.value_or(1.0));
    }
    // The average over the time each track takes
    double energy = 0.0;
    double time = 0.0;
    double peak = 0.0;
    for (const size_t track : album)
    {
        if (const Loudness *loudness = loudness_of(track))
        {
            const auto length = static_cast<double>(std::max<int64_t>(1, playlist.tracks()[track].duration_ms));
            energy += length * std::pow(10.0, loudness->lufs / 10.0);
            time += length;
            peak = std::max(peak, loudness->peak);
        }
    }
    return GainFor(10.0 * std::log10(energy / time), peak);
}

void VolumeLeveler::work(const std::stop_token &stop)
{
    readCache();
    std::unique_lock<std::mutex> lock(mutex_);
    while (changed_.wait(lock, stop, [this] { return !wanted_.empty(); }))
    {
        if (stop.stop_requested())
        {
            return;
        }
        const std::string path = wanted_.front();
        measuring_ = path;
        stop_measuring_ = std::stop_source();
        const std::stop_token stop_this = stop_measuring_.get_token();
        lock.unlock();

        std::optional<Loudness> loudness;
        try
        {
            loudness = lookUp(path, stop_this);
        }
        catch (const std::exception &e)
        {
            spdlog::warn("Can't measure the loudness of {}: {}", SafeText(path), e.what());
        }

        lock.lock();
        measuring_.clear();
        if (!stop_this.stop_requested())
        {
            known_[path] = loudness;
            std::erase(wanted_, path);
            changed_.notify_all();
        }
    }
}

// Each line has the modification time, the loudness, the peak and the path. New ones
// are added at the end, so that both players can do so at the same time, and the last
// one for a path counts.
void VolumeLeveler::readCache()
{
    std::ifstream in(cache_file_);
    std::string line;
    while (std::getline(in, line))
    {
        std::istringstream fields(line);
        fields.imbue(std::locale::classic());
        Measured measured;
        std::string path;
        // A damaged line shouldn't make a track silent: only take what can be measured
        if (fields >> measured.mtime >> measured.loudness.lufs >> measured.loudness.peak && fields.get() == ' ' &&
            std::getline(fields, path) && measured.loudness.lufs >= -70.0 && measured.loudness.lufs <= 50.0 &&
            measured.loudness.peak >= 0.0)
        {
            cache_[path] = measured;
        }
    }
}

std::optional<Loudness> VolumeLeveler::lookUp(const std::string &path, const std::stop_token &stop)
{
    std::error_code ec;
    const std::filesystem::path full = std::filesystem::absolute(path, ec);
    const std::string key = ec ? path : full.lexically_normal().string();
    const int64_t mtime = MetadataExtractor::getFileModificationTime(path);
    if (const auto found = cache_.find(key); found != cache_.end() && found->second.mtime == mtime)
    {
        return found->second.loudness;
    }
    if (const std::optional<Loudness> tagged = ReadLoudnessTags(path))
    {
        spdlog::debug("{}: {:.1f} LUFS according to its tags", SafeText(path), tagged->lufs);
        return tagged;
    }

    const std::optional<Loudness> loudness = MeasureLoudness(path, stop);
    if (stop.stop_requested())
    {
        return std::nullopt;
    }
    if (!loudness)
    {
        spdlog::info("{} is silent or can't be read, so its loudness is unknown", SafeText(path));
        return std::nullopt;
    }
    spdlog::debug("{}: measured {:.1f} LUFS, peak {:.2f}", SafeText(path), loudness->lufs, loudness->peak);
    cache_[key] = {mtime, *loudness};
    if (key.find('\n') == std::string::npos)
    {
        std::ostringstream entry;
        entry.imbue(std::locale::classic());
        entry << mtime << ' ' << std::fixed << std::setprecision(2) << loudness->lufs << ' ' << std::setprecision(4)
              << loudness->peak << ' ' << key << '\n';
        std::filesystem::create_directories(std::filesystem::path(cache_file_).parent_path(), ec);
        std::ofstream out(cache_file_, std::ios::app);
        out << entry.str() << std::flush;
        if (!out)
        {
            spdlog::warn("Can't write to {}", SafeText(cache_file_));
        }
    }
    return loudness;
}
