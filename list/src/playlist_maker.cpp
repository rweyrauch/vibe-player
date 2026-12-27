/*
 * vibe-player
 * list/src/playlist_maker.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playlist_maker.h"
#include "ai_backend_chatgpt.h"
#include "ai_backend_claude.h"
#include "ai_backend_keyword.h"
#include "ai_backend_llamacpp.h"
#include "metadata_cache.h"
#include "text_util.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <spdlog/spdlog.h>

namespace
{
// Every one of them is sent to the model, and has to fit in its reply
constexpr size_t kMostTracksToRefine = 500;

// Whether two paths are one file, also when one goes through a symbolic link
bool IsSameFile(const std::string &a, const std::string &b)
{
    std::error_code ec;
    return a == b || std::filesystem::equivalent(a, b, ec);
}

// The value of an environment variable; empty if it isn't set
std::string FromEnvironment(const char *name)
{
    const char *value = std::getenv(name);
    return value ? value : "";
}

std::string CountTracks(size_t count, const std::string &kind = "")
{
    return std::to_string(count) + " " + kind + (count == 1 ? "track" : "tracks");
}

void LimitArtists(std::vector<TrackMetadata> &tracks, const VarietyRules &variety, const Reporter &reporter,
                  size_t keep = 0)
{
    const size_t before = tracks.size();
    tracks = LimitPerArtist(tracks, variety.max_per_artist, keep);
    if (const size_t left_out = before - tracks.size(); left_out > 0)
    {
        reporter.info("Left out " + CountTracks(left_out) + " over the limit per artist");
    }
}

std::unordered_set<std::string> PathsOf(const std::vector<TrackMetadata> &tracks)
{
    std::unordered_set<std::string> paths;
    for (const TrackMetadata &track : tracks)
    {
        paths.insert(track.filepath);
    }
    return paths;
}

// Puts back the pinned tracks that the backend left out: each after the one that it came
// after in the playlist as it was, as far as that is still there
void AddPinned(std::vector<TrackMetadata> &tracks, const std::vector<TrackMetadata> &pinned,
               const std::vector<TrackMetadata> &before)
{
    const std::vector<TrackMetadata> &order = before.empty() ? pinned : before;
    const auto find = [](const std::vector<TrackMetadata> &list, const std::string &path)
    { return std::ranges::find(list, path, &TrackMetadata::filepath); };
    for (const TrackMetadata &track : pinned)
    {
        if (find(tracks, track.filepath) != tracks.end())
        {
            continue;
        }
        auto place = tracks.begin();
        for (auto earlier = find(order, track.filepath); earlier != order.begin();)
        {
            --earlier;
            if (const auto found = find(tracks, earlier->filepath); found != tracks.end())
            {
                place = tracks.begin() + (found - tracks.begin()) + 1;
                break;
            }
        }
        tracks.insert(place, track);
    }
}

// Has first the ones to keep, and then the others. Both stay in order.
size_t MoveToFront(std::vector<TrackMetadata> &tracks, const std::unordered_set<std::string> &paths)
{
    const auto others = std::ranges::stable_partition(
        tracks, [&](const TrackMetadata &track) { return paths.contains(track.filepath); });
    return tracks.size() - others.size();
}

// Adds the tracks that aren't in the library yet, and returns where in it all of them
// are. A track that is there twice counts once.
std::vector<size_t> AddToLibrary(const std::vector<TrackMetadata> &tracks, std::vector<TrackMetadata> &library)
{
    std::unordered_map<std::string, size_t> places;
    for (size_t i = 0; i < library.size(); ++i)
    {
        places.emplace(library[i].filepath, i);
    }
    std::vector<size_t> result;
    std::unordered_set<size_t> seen;
    for (const TrackMetadata &track : tracks)
    {
        const auto [place, is_new] = places.emplace(track.filepath, library.size());
        if (is_new)
        {
            library.push_back(track);
        }
        if (seen.insert(place->second).second)
        {
            result.push_back(place->second);
        }
    }
    return result;
}

void ReportChanges(const std::vector<TrackMetadata> &before, const std::vector<TrackMetadata> &after,
                   const Reporter &reporter)
{
    const std::unordered_set<std::string> old_paths = PathsOf(before), new_paths = PathsOf(after);
    const auto kept = static_cast<size_t>(
        std::ranges::count_if(new_paths, [&](const std::string &path) { return old_paths.contains(path); }));
    reporter.info("Kept " + CountTracks(kept) + ", removed " + std::to_string(old_paths.size() - kept) + ", added " +
                  std::to_string(new_paths.size() - kept));
}

// The tracks a backend chooses, with the one to find more like first
std::optional<std::vector<TrackMetadata>> ChooseTracks(AIBackend &backend, const std::vector<TrackMetadata> &library,
                                                       const PlaylistRequest &request, const Reporter &reporter,
                                                       const std::stop_token &stop)
{
    backend.setReporter(reporter);
    backend.setStopToken(stop);
    backend.setVariety(request.variety);
    backend.setWantReasons(request.reasons);
    backend.setTrackCount(request.length.empty() ? 0 : TracksToAskFor(request.length, library));

    // Only llama.cpp sends its reply in pieces
    const StreamCallback log_reply = [](const std::string &chunk, bool is_final)
    {
        spdlog::debug("{}", is_final ? "\n" : chunk);
    };
    const TrackMetadata *like = request.like ? &*request.like : nullptr;
    const auto indices = backend.generate(request.prompt, library, log_reply, request.verbose, like);
    if (stop.stop_requested())
    {
        return std::nullopt;
    }
    if (!indices)
    {
        reporter.error("Failed to generate AI playlist");
        return std::nullopt;
    }

    std::vector<TrackMetadata> tracks;
    for (const std::string &text : *indices)
    {
        size_t index = 0;
        const char *end = text.data() + text.size();
        const auto [rest, error] = std::from_chars(text.data(), end, index);
        if (error != std::errc() || rest != end || index >= library.size())
        {
            spdlog::warn("Ignoring invalid track index from backend: '{}'", text);
            continue;
        }
        if (like && IsSameFile(library[index].filepath, like->filepath))
        {
            continue; // It goes first, below
        }
        tracks.push_back(library[index]);
        TrackMetadata &track = tracks.back();
        if (const auto reason = backend.reasons().find(index); reason != backend.reasons().end())
        {
            track.reason = reason->second;
        }
        // Tracks that stay keep the reason they had, unless there is a new one
        if (track.reason.empty())
        {
            const auto before = std::ranges::find(request.refine, track.filepath, &TrackMetadata::filepath);
            track.reason = before != request.refine.end() ? before->reason : "";
        }
    }
    if (tracks.empty())
    {
        reporter.error("AI generated empty playlist");
        return std::nullopt;
    }
    if (like)
    {
        tracks.insert(tracks.begin(), *like);
        if (request.reasons)
        {
            tracks.front().reason = "The song to find more like";
        }
    }
    spdlog::info("The backend chose {} tracks", tracks.size());
    return tracks;
}
} // namespace

std::vector<TrackMetadata> LoadLibrary(const std::string &path, bool force_rescan, bool verbose)
{
    MetadataCache cache;

    // Scan and cache under one spelling of the path, so "Music", "Music/" and
    // "./Music" reuse the same cache entries
    const std::string library_root = MetadataCache::normalizeLibraryPath(path);

    // The cache is refreshed on every run: the library is walked again, and only
    // files that are new or whose modification time changed have their tags read
    std::optional<std::vector<TrackMetadata>> cached;
    if (!force_rescan)
    {
        cached = cache.load(library_root);
    }

    if (cached)
        spdlog::info("Refreshing cached metadata ({} tracks)...", cached->size());
    else
        spdlog::info("Scanning library and extracting metadata...");
    size_t reused = 0;
    auto metadata = MetadataExtractor::extractFromDirectory(library_root, true, verbose,
                                                            cached ? &*cached : nullptr, &reused);

    spdlog::info("Library has {} tracks ({} from cache, {} read)", metadata.size(), reused,
                 metadata.size() - reused);

    // Every entry came from the cache and none were dropped: nothing to write
    const bool unchanged = cached && reused == metadata.size() && cached->size() == metadata.size();
    if (!unchanged && !cache.save(library_root, metadata))
    {
        spdlog::warn("Failed to save metadata cache");
    }

    return metadata;
}

bool ApplyFilter(const TagFilter &filter, std::vector<TrackMetadata> &tracks, const Reporter &reporter)
{
    if (filter.empty())
    {
        return true;
    }
    const size_t total = tracks.size();
    tracks = filter.apply(tracks);
    if (tracks.empty())
    {
        reporter.error("No tracks match --genre, --artist and --year");
        return false;
    }
    reporter.info(std::to_string(tracks.size()) + " of " + std::to_string(total) + " tracks match the filters");
    return true;
}

std::optional<std::vector<TrackMetadata>> TracksToRefine(const Playlist &playlist,
                                                         const std::vector<TrackMetadata> &library,
                                                         const TagFilter &filter, const Reporter &reporter)
{
    std::unordered_map<std::string, const TrackMetadata *> by_path;
    for (const TrackMetadata &track : library)
    {
        by_path.emplace(track.filepath, &track);
    }

    std::vector<TrackMetadata> tracks;
    size_t unreadable = 0;
    bool followed_links = false;
    const std::vector<std::string> paths = playlist.resolvedPaths();
    const std::vector<std::string> &reasons = playlist.reasons();
    for (size_t i = 0; i < paths.size(); ++i)
    {
        const std::string &path = paths[i];
        auto found = by_path.find(path);
        if (found == by_path.end() && !followed_links)
        {
            // The library's own paths can go through symbolic links. Looking them all
            // up takes a moment, so only do it when it could help.
            for (const TrackMetadata &track : library)
            {
                std::error_code ec;
                const std::filesystem::path file = std::filesystem::canonical(track.filepath, ec);
                if (!ec)
                {
                    by_path.emplace(file.string(), &track);
                }
            }
            followed_links = true;
            found = by_path.find(path);
        }
        if (found != by_path.end())
        {
            tracks.push_back(*found->second);
        }
        else if (std::optional<TrackMetadata> track = MetadataExtractor::extract(path))
        {
            tracks.push_back(std::move(*track));
        }
        else
        {
            spdlog::warn("Can't read a track of the playlist: {}", SafeText(path));
            ++unreadable;
            continue;
        }
        tracks.back().reason = i < reasons.size() ? reasons[i] : "";
    }
    if (unreadable > 0)
    {
        reporter.warning("Left out " + CountTracks(unreadable) + " of the playlist that can't be read");
    }
    if (tracks.empty())
    {
        reporter.error("None of the tracks in the playlist can be read");
        return std::nullopt;
    }

    if (!filter.empty())
    {
        const size_t before = tracks.size();
        tracks = filter.apply(tracks);
        if (tracks.empty())
        {
            reporter.error("No tracks in the playlist match --genre, --artist and --year");
            return std::nullopt;
        }
        if (const size_t left_out = before - tracks.size(); left_out > 0)
        {
            reporter.info("Left out " + CountTracks(left_out) + " of the playlist that the filters don't match");
        }
    }
    return tracks;
}

std::unique_ptr<AIBackend> CreateBackend(const BackendOptions &options, const Reporter &reporter)
{
    std::unique_ptr<AIBackend> backend;
    if (options.type == "claude")
    {
        const std::string api_key = FromEnvironment("ANTHROPIC_API_KEY");
        if (api_key.empty())
        {
            reporter.error("ANTHROPIC_API_KEY environment variable not set\n"
                           "Set it with: export ANTHROPIC_API_KEY=your_key_here");
            return nullptr;
        }
        // Anything but a preset is a full model ID
        static const std::set<std::string> presets = {"fast", "balanced", "best", "haiku", "sonnet", "opus"};
        const std::string &model = options.claude_model;
        backend = presets.contains(model) ? std::make_unique<ClaudeBackend>(api_key, ClaudeBackend::parseModelPreset(model))
                                          : std::make_unique<ClaudeBackend>(api_key, model);
    }
    else if (options.type == "chatgpt")
    {
        const std::string api_key = FromEnvironment("OPENAI_API_KEY");
        if (api_key.empty())
        {
            reporter.error("OPENAI_API_KEY environment variable not set\n"
                           "Set it with: export OPENAI_API_KEY=your_key_here");
            return nullptr;
        }
        static const std::set<std::string> presets = {"fast", "balanced", "best", "mini", "terra", "sol", "astra"};
        const std::string &model = options.chatgpt_model;
        backend = presets.contains(model)
                      ? std::make_unique<ChatGPTBackend>(api_key, ChatGPTBackend::parseModelPreset(model))
                      : std::make_unique<ChatGPTBackend>(api_key, model);
    }
    else if (options.type == "llamacpp")
    {
        if (options.llama_model_path.empty())
        {
            reporter.error("--ai-model required for llamacpp backend\nExample: --ai-model=/path/to/model.gguf");
            return nullptr;
        }
        if (options.llama_context_size <= 0)
        {
            reporter.error("--ai-context-size must be a positive number of tokens");
            return nullptr;
        }
        if (options.llama_threads <= 0)
        {
            reporter.error("--ai-threads must be a positive number");
            return nullptr;
        }
        auto llama = std::make_unique<LlamaCppBackend>(options.llama_model_path);
        LlamaConfig config;
        config.context_size = options.llama_context_size;
        config.threads = options.llama_threads;
        llama->setConfig(config);
        backend = std::move(llama);
    }
    else if (options.type == "keyword")
    {
        backend = std::make_unique<KeywordBackend>();
    }
    else
    {
        reporter.error("Invalid AI backend '" + SafeText(options.type) +
                       "'\nValid options: 'claude', 'chatgpt', 'llamacpp', or 'keyword'");
        return nullptr;
    }

    std::string problem;
    if (!backend->validate(problem))
    {
        reporter.error(problem);
        return nullptr;
    }
    return backend;
}

std::optional<std::vector<TrackMetadata>> MakePlaylist(AIBackend *backend, const std::vector<TrackMetadata> &library,
                                                       const PlaylistRequest &request, const Reporter &reporter,
                                                       const std::stop_token &stop)
{
    const PlaylistLength &length = request.length;
    const VarietyRules &variety = request.variety;
    // The song to find more like stays first
    const size_t keep = backend && request.like ? 1 : 0;

    const bool refining = backend && !request.refine.empty();
    if (refining && !backend->canRefine())
    {
        reporter.error("The keyword backend can't change a playlist: use claude, chatgpt or llamacpp");
        return std::nullopt;
    }
    if (refining && request.refine.size() > kMostTracksToRefine)
    {
        reporter.error("The playlist is too long to change with AI: it has " + CountTracks(request.refine.size()) +
                       ", and the most is " + std::to_string(kMostTracksToRefine));
        return std::nullopt;
    }

    std::vector<TrackMetadata> tracks;
    if (backend)
    {
        std::optional<std::vector<TrackMetadata>> chosen;
        if (refining)
        {
            std::vector<TrackMetadata> choices = library;
            backend->setCurrentPlaylist(AddToLibrary(request.refine, choices));
            backend->setPinned(AddToLibrary(request.pinned, choices));
            chosen = ChooseTracks(*backend, choices, request, reporter, stop);
        }
        else
        {
            backend->setCurrentPlaylist({});
            backend->setPinned({});
            chosen = ChooseTracks(*backend, library, request, reporter, stop);
        }
        if (!chosen)
        {
            return std::nullopt;
        }
        tracks = std::move(*chosen);
        AddPinned(tracks, request.pinned, request.refine);

        // The limits leave out tracks from the end, so what has to stay goes first for now
        std::unordered_set<std::string> to_keep = PathsOf(request.pinned);
        if (keep > 0)
        {
            to_keep.insert(tracks.front().filepath);
        }
        const std::vector<TrackMetadata> in_order = tracks;
        const size_t keep_count = MoveToFront(tracks, to_keep);
        LimitArtists(tracks, variety, reporter, keep_count);
        if (!length.empty())
        {
            tracks = CutToLength(tracks, length, keep_count);
        }
        const std::unordered_set<std::string> left = PathsOf(tracks);
        tracks = in_order;
        std::erase_if(tracks, [&](const TrackMetadata &track) { return !left.contains(track.filepath); });

        if (!length.empty())
        {
            const size_t kept = tracks.size();
            if (refining)
            {
                // Without the tracks that the backend has just taken out
                std::vector<TrackMetadata> others = library;
                std::erase_if(others, [old = PathsOf(request.refine)](const TrackMetadata &track)
                              { return old.contains(track.filepath); });
                tracks = FillToLength(std::move(tracks), length, others, variety.max_per_artist);
            }
            else
            {
                tracks = FillToLength(std::move(tracks), length, library, variety.max_per_artist);
            }
            if (tracks.size() > kept)
            {
                for (size_t i = kept; request.reasons && i < tracks.size(); ++i)
                {
                    tracks[i].reason = "Similar to the others, added to reach the length";
                }
                reporter.info("Added " + CountTracks(tracks.size() - kept, "similar ") + " to reach the length");
            }
        }
    }
    else
    {
        tracks = library;
    }

    if (request.shuffle)
    {
        std::mt19937 random(std::random_device{}());
        std::shuffle(tracks.begin() + static_cast<std::ptrdiff_t>(keep), tracks.end(), random);
        spdlog::info("Playlist shuffled");
    }

    // Without a backend, tracks are left out after shuffling, so that each run picks
    // others
    if (!backend)
    {
        LimitArtists(tracks, variety, reporter);
        if (!length.empty())
        {
            tracks = CutToLength(tracks, length);
        }
    }

    if (variety.spread_artists)
    {
        tracks = SpreadArtists(tracks, keep);
        if (HasArtistTwiceInARow(tracks))
        {
            reporter.warning("Too many tracks by one artist to keep them all apart");
        }
    }

    if (!length.empty())
    {
        if (tracks.empty())
        {
            reporter.error("No tracks fit in " + DescribePlayingTime(length.duration_ms));
            return std::nullopt;
        }
        if (IsTooShort(tracks, length))
        {
            reporter.warning("Not enough tracks to reach the length");
        }
        reporter.info("Playlist: " + CountTracks(tracks.size()) + ", " + DescribePlayingTime(PlayingTime(tracks)));
    }
    if (refining)
    {
        ReportChanges(request.refine, tracks, reporter);
    }
    return tracks;
}

PlaylistFormat FormatForFile(const std::string &filename)
{
    std::string lower = filename;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.ends_with(".m3u") || lower.ends_with(".m3u8") ? PlaylistFormat::M3U : PlaylistFormat::TEXT;
}
