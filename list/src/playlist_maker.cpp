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
#include <utility>

#include <spdlog/spdlog.h>

namespace
{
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

void LimitArtists(std::vector<TrackMetadata> &tracks, const VarietyRules &variety, const Reporter &reporter)
{
    const size_t before = tracks.size();
    tracks = LimitPerArtist(tracks, variety.max_per_artist);
    if (const size_t left_out = before - tracks.size(); left_out > 0)
    {
        reporter.info("Left out " + CountTracks(left_out) + " over the limit per artist");
    }
}

// The tracks a backend chooses, with the one to find more like first
std::optional<std::vector<TrackMetadata>> ChooseTracks(AIBackend &backend, const std::vector<TrackMetadata> &library,
                                                       const PlaylistRequest &request, const Reporter &reporter,
                                                       const std::stop_token &stop)
{
    backend.setReporter(reporter);
    backend.setStopToken(stop);
    backend.setVariety(request.variety);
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
    }
    if (tracks.empty())
    {
        reporter.error("AI generated empty playlist");
        return std::nullopt;
    }
    if (like)
    {
        tracks.insert(tracks.begin(), *like);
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

    std::vector<TrackMetadata> tracks;
    if (backend)
    {
        std::optional<std::vector<TrackMetadata>> chosen = ChooseTracks(*backend, library, request, reporter, stop);
        if (!chosen)
        {
            return std::nullopt;
        }
        tracks = std::move(*chosen);
        LimitArtists(tracks, variety, reporter);
        if (!length.empty())
        {
            tracks = CutToLength(tracks, length, keep);
            const size_t kept = tracks.size();
            tracks = FillToLength(std::move(tracks), length, library, variety.max_per_artist);
            if (tracks.size() > kept)
            {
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
    return tracks;
}

PlaylistFormat FormatForFile(const std::string &filename)
{
    std::string lower = filename;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.ends_with(".m3u") || lower.ends_with(".m3u8") ? PlaylistFormat::M3U : PlaylistFormat::TEXT;
}
