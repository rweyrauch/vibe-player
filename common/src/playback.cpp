/*
 * vibe-player
 * common/src/playback.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playback.h"
#include "text_util.h"
#include "volume_leveler.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include <spdlog/spdlog.h>

namespace
{
    // Loads the playlist's current track, at the right loudness if that is known
    bool load(AudioPlayer &player, const Playlist &playlist)
    {
        if (!player.loadFile(playlist.current().filepath))
        {
            return false;
        }
        if (VolumeLeveler *leveler = player.leveler())
        {
            // Long enough for what was measured before or is in the tags. Measuring
            // takes longer: the track starts, and is adjusted while it plays.
            constexpr std::chrono::milliseconds kLongestWait(150);
            leveler->prepare(playlist, playlist.currentIndex(), std::nullopt);
            leveler->wait(kLongestWait);
            player.setGain(leveler->gain(playlist, playlist.currentIndex()));
        }
        return true;
    }

    // Loads the playlist's current track, logging it if it can't be loaded
    bool tryLoad(AudioPlayer &player, const Playlist &playlist, size_t *skipped)
    {
        if (load(player, playlist))
        {
            return true;
        }
        spdlog::warn("Skipping unreadable track {}: {}", playlist.currentIndex() + 1,
                     SafeText(playlist.current().filepath));
        if (skipped)
        {
            ++*skipped;
        }
        return false;
    }

    // Drops the queued track, as its place in the playlist is about to change
    void clearQueue(AudioPlayer &player, Playlist &playlist)
    {
        player.clearNext();
        if (const std::optional<size_t> index = player.takeAdvance())
        {
            playlist.setIndex(*index);
        }
    }

    // Where the file is in the playlist
    std::optional<size_t> find(const Playlist &playlist, const std::string &path)
    {
        std::error_code ec;
        const std::filesystem::path file = std::filesystem::canonical(path, ec);
        for (size_t i = 0; i < playlist.tracks().size(); ++i)
        {
            const std::string &other = playlist.tracks()[i].filepath;
            if (other == path || (!ec && other == file.string()))
            {
                return i;
            }
        }
        return std::nullopt;
    }
}

bool LoadFirstPlayable(AudioPlayer &player, Playlist &playlist, bool wrap, size_t *skipped)
{
    for (size_t attempt = 0; attempt < playlist.size(); ++attempt)
    {
        if (tryLoad(player, playlist, skipped))
        {
            return true;
        }

        if (playlist.hasNext())
        {
            playlist.advance();
        }
        else if (wrap)
        {
            playlist.reset();
        }
        else
        {
            return false;
        }
    }
    return false;
}

bool JumpToTrack(AudioPlayer &player, Playlist &playlist, size_t index, int step, size_t *skipped)
{
    if (index >= playlist.size())
    {
        return false;
    }

    // Remember where we were, in case no track in that direction can be loaded
    const size_t original = playlist.currentIndex();
    const int64_t position = player.getPosition();
    const bool was_playing = player.isPlaying();
    const bool was_paused = player.isPaused();

    playlist.setIndex(index);
    while (true)
    {
        if (tryLoad(player, playlist, skipped))
        {
            player.play();
            return true;
        }

        if (step > 0 && playlist.hasNext())
        {
            playlist.advance();
        }
        else if (step < 0 && playlist.hasPrevious())
        {
            playlist.previous();
        }
        else
        {
            break;
        }

        if (playlist.currentIndex() == original)
        {
            break; // Back where we started: restore its position below
        }
    }

    spdlog::warn("No playable track found; staying on track {}", original + 1);
    playlist.setIndex(original);
    if (load(player, playlist))
    {
        if (position > 0)
        {
            player.seek(position);
        }
        if (was_playing || was_paused)
        {
            player.play();
            if (was_paused)
            {
                player.pause();
            }
        }
    }
    return false;
}

bool AdvanceIfFinished(AudioPlayer &player, Playlist &playlist, RepeatMode repeat, size_t *skipped)
{
    // Asked for first: a track that ends right after this is dealt with next time
    const bool finished = player.hasFinished();

    // Playback has already gone on to the track queued below. The play order may
    // have changed since then.
    if (const std::optional<size_t> index = player.takeAdvance())
    {
        if (index != playlist.firstIndex())
        {
            playlist.bringForward(*index);
        }
        playlist.setIndex(*index);
    }

    std::optional<size_t> next = playlist.nextIndex();
    if (repeat == RepeatMode::One)
    {
        next = playlist.currentIndex();
    }
    else if (!next && repeat == RepeatMode::All)
    {
        next = playlist.firstIndex();
    }

    if (!finished)
    {
        VolumeLeveler *leveler = player.leveler();
        if (leveler)
        {
            leveler->prepare(playlist, playlist.currentIndex(), next);
            player.setGain(leveler->gain(playlist, playlist.currentIndex()));
        }

        // Near the end, get the next track ready so that it follows without a gap.
        // If it can't, it is loaded (or skipped) the usual way once this one ends.
        constexpr int64_t kQueueAheadMs = 10'000;
        const int64_t duration = player.getDuration(); // 0 if unknown
        const bool near_end = duration == 0 || duration - player.getPosition() < kQueueAheadMs;
        if (near_end && next)
        {
            player.queueNext(playlist.tracks()[*next].filepath, *next);
            if (leveler)
            {
                player.setNextGain(leveler->gain(playlist, *next));
            }
        }
        else
        {
            player.clearNext(); // Repeat or shuffle may have changed since it was queued
        }
        return false;
    }

    if (!next)
    {
        return true; // End of playlist
    }

    playlist.setIndex(*next);
    if (LoadFirstPlayable(player, playlist, repeat != RepeatMode::Off, skipped))
    {
        player.play();
        return false;
    }
    return true; // Nothing left that can be played
}

bool ReplacePlaylist(AudioPlayer &player, Playlist &playlist, Playlist next, bool start_over, bool &extra_first)
{
    clearQueue(player, playlist);
    const bool stopped = !player.isPlaying() && !player.isPaused();
    const TrackMetadata current = playlist.current();
    const std::optional<size_t> place = start_over ? std::nullopt : find(next, current.filepath);
    const bool load_first = start_over || (stopped && !place);
    if (place)
    {
        next.setIndex(*place);
    }
    else if (!load_first)
    {
        next.prepend(current);
    }
    next.setShuffle(playlist.shuffled());

    if (load_first)
    {
        if (!LoadFirstPlayable(player, next, /*wrap=*/false))
        {
            LoadFirstPlayable(player, playlist, /*wrap=*/true);
            return false;
        }
        if (start_over)
        {
            player.play();
        }
    }
    extra_first = !place && !load_first;
    playlist = std::move(next);
    return true;
}

void RemoveTrack(AudioPlayer &player, Playlist &playlist, size_t index)
{
    clearQueue(player, playlist);
    if (index != playlist.currentIndex())
    {
        playlist.remove(index);
    }
}
