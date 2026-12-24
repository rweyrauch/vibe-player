/*
 * vibe-player
 * list/src/main.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "metadata.h"
#include "metadata_cache.h"
#include "playlist.h"
#include "text_util.h"
#include "ai_backend.h"
#include "ai_backend_claude.h"
#include "ai_backend_llamacpp.h"
#include "ai_backend_chatgpt.h"
#include "ai_backend_keyword.h"
#include "playlist_length.h"
#include "tag_filter.h"
#include "variety.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <cxxopts.hpp>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>

void InitializeLogger(bool verbose)
{
    namespace fs = std::filesystem;

    // Create log directory if it doesn't exist
    const char *home_env = std::getenv("HOME");
    std::string home = home_env ? home_env : ".";
    fs::path log_dir = fs::path(home) / ".cache" / "vibe-playlist";

    try
    {
        fs::create_directories(log_dir);

        // Create file logger
        auto log_path = log_dir / "vibe-playlist.log";
        auto logger = spdlog::basic_logger_mt("vibe-playlist", log_path.string());
        spdlog::set_default_logger(logger);

        // Only log problems, unless asked for more
        if (verbose)
        {
            spdlog::set_level(spdlog::level::debug);
            spdlog::info("Verbose logging enabled");
        }
        else
        {
            spdlog::set_level(spdlog::level::warn);
        }

        spdlog::info("Vibe Playlist Generator started");
        spdlog::info("Log file: {}", log_path.string());
    }
    catch (const std::exception &e)
    {
        std::cerr << "Warning: Failed to initialize logger: " << e.what() << std::endl;
    }
}

std::vector<TrackMetadata> GetLibraryMetadata(
    const std::string &library_path,
    bool force_rescan = false,
    bool verbose = false)
{
    MetadataCache cache;

    // Scan and cache under one spelling of the path, so "Music", "Music/" and
    // "./Music" reuse the same cache entries
    const std::string library_root = MetadataCache::normalizeLibraryPath(library_path);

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

// Whether two paths are one file, also when one goes through a symbolic link
static bool IsSameFile(const std::string &a, const std::string &b)
{
    std::error_code ec;
    return a == b || std::filesystem::equivalent(a, b, ec);
}

// Reads the filter options, each of which can be given more than once. Prints an
// error and returns nothing if one makes no sense.
static std::optional<TagFilter> ReadFilter(const cxxopts::ParseResult &result)
{
    TagFilter filter;
    // Not as<std::vector>(), which splits "Earth, Wind & Fire" at the comma
    for (const cxxopts::KeyValue &option : result.arguments())
    {
        if ((option.key() == "genre" && !filter.addGenre(option.value())) ||
            (option.key() == "artist" && !filter.addArtist(option.value())))
        {
            std::cerr << "Error: --" << option.key() << " needs a name with letters or digits" << std::endl;
            return std::nullopt;
        }
        if (option.key() == "year" && !filter.addYears(option.value()))
        {
            std::cerr << "Error: --year must be a year, a range such as 1980-1989 or 2010-, or a decade such as 1980s"
                      << std::endl;
            return std::nullopt;
        }
    }
    return filter;
}

// Leaves only the tracks that pass the filter. Prints an error and returns false
// if there are none.
static bool ApplyFilter(const TagFilter &filter, std::vector<TrackMetadata> &tracks)
{
    if (filter.empty())
    {
        return true;
    }
    const size_t total = tracks.size();
    tracks = filter.apply(tracks);
    if (tracks.empty())
    {
        std::cerr << "Error: No tracks match --genre, --artist and --year" << std::endl;
        return false;
    }
    std::cerr << tracks.size() << " of " << total << " tracks match the filters" << std::endl;
    return true;
}

static int Run(int argc, char *argv[])
{
    // Parse command line arguments using cxxopts
    cxxopts::Options options("vibe-playlist",
                             "Vibe Playlist Generator - Generate music playlists");

    // clang-format off
    options.add_options()
        ("d,directory", "Generate playlist from directory", cxxopts::value<std::string>())
        ("f,file", "Generate playlist from single file", cxxopts::value<std::string>())
        ("input", "Audio file (same as --file)", cxxopts::value<std::string>())
        ("l,library", "Music library to choose tracks from", cxxopts::value<std::string>())
        ("p,prompt", "Generate AI playlist from description", cxxopts::value<std::string>())
        ("like", "Generate AI playlist of songs like this audio file", cxxopts::value<std::string>())
        ("ai-backend", "AI backend: 'claude', 'chatgpt', 'llamacpp' or 'keyword'", cxxopts::value<std::string>()->default_value("claude"))
        ("claude-model", "Claude model preset: 'fast' (Haiku), 'balanced' (Sonnet), 'best' (Opus) or full model ID", cxxopts::value<std::string>()->default_value("fast"))
        ("chatgpt-model", "ChatGPT model preset: 'fast' (GPT-6.1 Terra), 'balanced' (GPT-6.2 Sol), 'best' (GPT-6.3 Astra) or full model ID", cxxopts::value<std::string>()->default_value("fast"))
        ("ai-model", "Path to GGUF model file (required for llamacpp backend)", cxxopts::value<std::string>())
        ("ai-context-size", "Context size for llama.cpp", cxxopts::value<int>()->default_value("4096"))
        ("ai-threads", "Number of threads for llama.cpp", cxxopts::value<int>()->default_value("4"))
        ("genre", "Only tracks of this genre, such as rock (can be repeated for more genres)", cxxopts::value<std::string>())
        ("artist", "Only tracks by this artist (can be repeated for more artists)", cxxopts::value<std::string>())
        ("year", "Only tracks from this year, range or decade, such as 1985, 1980-1989, 2010- or 1980s (can be repeated)", cxxopts::value<std::string>())
        ("tracks", "Number of tracks in the playlist", cxxopts::value<std::string>())
        ("duration", "Approximate playing time: minutes, or for example 1h30m", cxxopts::value<std::string>())
        ("max-per-artist", "Most tracks by the same artist", cxxopts::value<std::string>())
        ("spread-artists", "Avoid two tracks in a row by the same artist")
        ("force-scan", "Force rescan library metadata (ignore cache)")
        ("verbose", "Display AI prompts and debug information")
        ("s,shuffle", "Shuffle playlist")
        ("save", "Save playlist to file instead of stdout (.m3u or .m3u8 for M3U, otherwise one path per line)", cxxopts::value<std::string>())
        ("version", "Print the version")
        ("h,help", "Print usage");
    // clang-format on

    options.parse_positional({"input"});
    options.positional_help("<audio_file>");

    cxxopts::ParseResult result;
    try
    {
        result = options.parse(argc, argv);
    }
    catch (const cxxopts::exceptions::exception &e)
    {
        std::cerr << "Error parsing options: " << e.what() << std::endl;
        std::cerr << options.help() << std::endl;
        return EXIT_FAILURE;
    }

    if (result.contains("help"))
    {
        std::cout << options.help() << std::endl;
        return EXIT_SUCCESS;
    }

    if (result.contains("version"))
    {
        std::cout << "vibe-playlist " VIBE_PLAYER_VERSION << std::endl;
        return EXIT_SUCCESS;
    }

    if (!result.unmatched().empty())
    {
        std::cerr << "Error: Unexpected argument '" << SafeText(result.unmatched().front())
                  << "' (only one audio file can be given)" << std::endl;
        return EXIT_FAILURE;
    }

    if (result.contains("file") && result.contains("input"))
    {
        std::cerr << "Error: Give the audio file either with --file or on its own, not both" << std::endl;
        return EXIT_FAILURE;
    }

    if (result.contains("like") &&
        (result.contains("file") || result.contains("input") || result.contains("directory")))
    {
        std::cerr << "Error: --like can't be used with --directory or --file; use --library to say where to look"
                  << std::endl;
        return EXIT_FAILURE;
    }

    PlaylistLength length;
    const bool has_length = result.contains("tracks") || result.contains("duration");
    if (has_length)
    {
        if (result.contains("tracks") && result.contains("duration"))
        {
            std::cerr << "Error: Give either --tracks or --duration, not both" << std::endl;
            return EXIT_FAILURE;
        }
        if (result.contains("file") || result.contains("input"))
        {
            std::cerr << "Error: --tracks and --duration can't be used with a single file" << std::endl;
            return EXIT_FAILURE;
        }
        if (result.contains("tracks"))
        {
            const auto tracks = ParseTrackCount(result["tracks"].as<std::string>());
            if (!tracks)
            {
                std::cerr << "Error: --tracks must be a number from 1 to 10000" << std::endl;
                return EXIT_FAILURE;
            }
            length.tracks = *tracks;
        }
        else
        {
            const auto duration = ParsePlayingTime(result["duration"].as<std::string>());
            if (!duration)
            {
                std::cerr << "Error: --duration must be a number of minutes, or a time such as 2h or 1h30m"
                             " (at most 1000h)" << std::endl;
                return EXIT_FAILURE;
            }
            length.duration_ms = *duration;
        }
    }

    const std::optional<TagFilter> filter = ReadFilter(result);
    if (!filter)
    {
        return EXIT_FAILURE;
    }
    if (!filter->empty() && (result.contains("file") || result.contains("input")))
    {
        std::cerr << "Error: --genre, --artist and --year can't be used with a single file" << std::endl;
        return EXIT_FAILURE;
    }

    VarietyRules variety;
    variety.spread_artists = result.contains("spread-artists");
    if (result.contains("max-per-artist"))
    {
        const auto max_per_artist = ParseTrackCount(result["max-per-artist"].as<std::string>());
        if (!max_per_artist)
        {
            std::cerr << "Error: --max-per-artist must be a number from 1 to 10000" << std::endl;
            return EXIT_FAILURE;
        }
        variety.max_per_artist = *max_per_artist;
    }

    const bool shuffle = result.contains("shuffle");
    const bool force_scan = result.contains("force-scan");
    const bool verbose = result.contains("verbose");
    const bool save_to_file = result.contains("save");

    // Initialize logger
    InitializeLogger(verbose);

    std::vector<TrackMetadata> playlist_tracks;
    // Without AI, tracks are left out after shuffling, so that each run picks others
    bool choose_after_shuffling = false;
    const auto limit_artists = [&]()
    {
        const size_t before = playlist_tracks.size();
        playlist_tracks = LimitPerArtist(playlist_tracks, variety.max_per_artist);
        if (const size_t left_out = before - playlist_tracks.size(); left_out > 0)
        {
            std::cerr << "Left out " << left_out << (left_out == 1 ? " track" : " tracks") << " over the limit per artist"
                      << std::endl;
        }
    };

    // AI Playlist mode
    if (result.contains("prompt") || result.contains("like"))
    {
        if (!result.contains("library"))
        {
            std::cerr << "Error: --library required with " << (result.contains("like") ? "--like" : "--prompt") << std::endl;
            std::cerr << options.help() << std::endl;
            return EXIT_FAILURE;
        }

        std::string library_path = result["library"].as<std::string>();
        // The API requests are JSON, which has to be valid UTF-8
        const std::string prompt_text =
            result.contains("prompt") ? SanitizeUtf8(result["prompt"].as<std::string>()) : "";
        std::string backend_type = result["ai-backend"].as<std::string>();

        // The song to find more like. It doesn't have to be in the library.
        std::optional<TrackMetadata> like;
        if (result.contains("like"))
        {
            const std::string like_path = MetadataCache::normalizeLibraryPath(result["like"].as<std::string>());
            like = MetadataExtractor::extract(like_path, verbose);
            if (!like)
            {
                std::cerr << "Error: Failed to extract metadata from file: " << SafeText(like_path) << std::endl;
                return EXIT_FAILURE;
            }
        }

        // Get or generate metadata
        auto library_metadata = GetLibraryMetadata(library_path, force_scan, verbose);

        if (library_metadata.empty())
        {
            std::cerr << "Error: No audio files found in library" << std::endl;
            return EXIT_FAILURE;
        }

        // The backend, and what is added to reach a length, only see these
        if (!ApplyFilter(*filter, library_metadata))
        {
            return EXIT_FAILURE;
        }

        // Create backend based on flag
        std::unique_ptr<AIBackend> backend;
        StreamCallback stream_cb = nullptr;

        if (backend_type == "claude")
        {
            // Check for API key
            const char *api_key = std::getenv("ANTHROPIC_API_KEY");
            if (!api_key || strlen(api_key) == 0)
            {
                std::cerr << "Error: ANTHROPIC_API_KEY environment variable not set" << std::endl;
                std::cerr << "Set it with: export ANTHROPIC_API_KEY=your_key_here" << std::endl;
                return EXIT_FAILURE;
            }

            // Get model selection
            std::string model_selection = result["claude-model"].as<std::string>();

            // Check if it's a preset or a full model ID
            if (model_selection == "fast" || model_selection == "balanced" ||
                model_selection == "best" || model_selection == "haiku" ||
                model_selection == "sonnet" || model_selection == "opus")
            {
                ClaudeModel model = ClaudeBackend::parseModelPreset(model_selection);
                backend = std::make_unique<ClaudeBackend>(api_key, model);
            }
            else
            {
                // Use as full model ID
                backend = std::make_unique<ClaudeBackend>(api_key, model_selection);
            }
        }
        else if (backend_type == "llamacpp")
        {
            // Check for model path
            if (!result.contains("ai-model"))
            {
                std::cerr << "Error: --ai-model required for llamacpp backend" << std::endl;
                std::cerr << "Example: --ai-model=/path/to/model.gguf" << std::endl;
                return EXIT_FAILURE;
            }

            std::string model_path = result["ai-model"].as<std::string>();
            auto llamacpp_backend = std::make_unique<LlamaCppBackend>(model_path);

            // Configure llama.cpp
            LlamaConfig config;
            config.context_size = result["ai-context-size"].as<int>();
            config.threads = result["ai-threads"].as<int>();
            if (config.context_size <= 0)
            {
                std::cerr << "Error: --ai-context-size must be a positive number of tokens" << std::endl;
                return EXIT_FAILURE;
            }
            if (config.threads <= 0)
            {
                std::cerr << "Error: --ai-threads must be a positive number" << std::endl;
                return EXIT_FAILURE;
            }
            llamacpp_backend->setConfig(config);

            // Setup streaming callback for progress
            stream_cb = [](const std::string &chunk, bool is_final)
            {
                if (!is_final)
                {
                    spdlog::debug(chunk);
                }
                else
                {
                    spdlog::debug("\n");
                }
            };

            backend = std::move(llamacpp_backend);
        }
        else if (backend_type == "chatgpt")
        {
            // Check for API key
            const char *api_key = std::getenv("OPENAI_API_KEY");
            if (!api_key || strlen(api_key) == 0)
            {
                std::cerr << "Error: OPENAI_API_KEY environment variable not set" << std::endl;
                std::cerr << "Set it with: export OPENAI_API_KEY=your_key_here" << std::endl;
                return EXIT_FAILURE;
            }

            // Get model selection
            std::string model_selection = result["chatgpt-model"].as<std::string>();

            // Check if it's a preset or a full model ID
            if (model_selection == "fast" || model_selection == "balanced" ||
                model_selection == "best" || model_selection == "mini" ||
                model_selection == "terra" || model_selection == "sol" ||
                model_selection == "astra")
            {
                ChatGPTModel model = ChatGPTBackend::parseModelPreset(model_selection);
                backend = std::make_unique<ChatGPTBackend>(api_key, model);
            }
            else
            {
                // Use as full model ID
                backend = std::make_unique<ChatGPTBackend>(api_key, model_selection);
            }
        }
        else if (backend_type == "keyword")
        {
            // Keyword matching backend - no configuration needed
            backend = std::make_unique<KeywordBackend>();
        }
        else
        {
            std::cerr << "Error: Invalid AI backend '" << backend_type << "'" << std::endl;
            std::cerr << "Valid options: 'claude', 'chatgpt', 'llamacpp', or 'keyword'" << std::endl;
            return EXIT_FAILURE;
        }

        // Validate backend
        std::string error_msg;
        if (!backend->validate(error_msg))
        {
            std::cerr << "Error: " << error_msg << std::endl;
            return EXIT_FAILURE;
        }

        backend->setVariety(variety);
        if (has_length)
        {
            backend->setTrackCount(TracksToAskFor(length, library_metadata));
        }

        // Generate playlist
        auto track_indices = backend->generate(prompt_text, library_metadata, stream_cb, verbose, like ? &*like : nullptr);

        if (!track_indices)
        {
            std::cerr << "Error: Failed to generate AI playlist" << std::endl;
            return EXIT_FAILURE;
        }

        // Convert indices to track metadata
        for (const auto &idx_str : *track_indices)
        {
            size_t idx = 0;
            const char *end = idx_str.data() + idx_str.size();
            auto [ptr, ec] = std::from_chars(idx_str.data(), end, idx);
            if (ec != std::errc() || ptr != end || idx >= library_metadata.size())
            {
                spdlog::warn("Ignoring invalid track index from backend: '{}'", idx_str);
                continue;
            }
            if (like && IsSameFile(library_metadata[idx].filepath, like->filepath))
            {
                continue; // It goes first, below
            }
            playlist_tracks.push_back(library_metadata[idx]);
        }

        if (playlist_tracks.empty())
        {
            std::cerr << "Error: AI generated empty playlist" << std::endl;
            return EXIT_FAILURE;
        }

        if (like)
        {
            playlist_tracks.insert(playlist_tracks.begin(), *like);
        }

        limit_artists(); // The song given with --like is first, so it stays
        if (has_length)
        {
            playlist_tracks = CutToLength(playlist_tracks, length, like ? 1 : 0);
            const size_t kept = playlist_tracks.size();
            playlist_tracks = FillToLength(std::move(playlist_tracks), length, library_metadata, variety.max_per_artist);
            if (playlist_tracks.size() > kept)
            {
                const size_t added = playlist_tracks.size() - kept;
                std::cerr << "Added " << added << (added == 1 ? " similar track" : " similar tracks")
                          << " to reach the length" << std::endl;
            }
        }

        spdlog::info("Generated AI playlist with {} tracks", playlist_tracks.size());
    }
    else if (result.contains("directory"))
    {
        // Directory mode. Make the path absolute so the playlist's paths are
        // too: the players resolve relative paths against the playlist's
        // folder (or their own, for --stdin), not the folder this ran in
        std::string dir_path = MetadataCache::normalizeLibraryPath(result["directory"].as<std::string>());

        spdlog::info("Scanning directory and extracting metadata...");
        playlist_tracks = MetadataExtractor::extractFromDirectory(dir_path, true, verbose);

        if (playlist_tracks.empty())
        {
            std::cerr << "No audio files found in directory: " << SafeText(dir_path) << std::endl;
            return EXIT_FAILURE;
        }

        spdlog::info("Found {} audio file(s) in directory", playlist_tracks.size());
        if (!ApplyFilter(*filter, playlist_tracks))
        {
            return EXIT_FAILURE;
        }
        choose_after_shuffling = true;
    }
    else if (result.contains("file") || result.contains("input"))
    {
        // Single file mode: --file, or a file named without an option
        // (made absolute, as in directory mode)
        std::string file_path = MetadataCache::normalizeLibraryPath(
            result[result.contains("file") ? "file" : "input"].as<std::string>());

        // Extract metadata for the single file
        auto metadata = MetadataExtractor::extract(file_path, verbose);
        if (metadata)
        {
            playlist_tracks.push_back(*metadata);
        }
        else
        {
            std::cerr << "Error: Failed to extract metadata from file: " << SafeText(file_path) << std::endl;
            return EXIT_FAILURE;
        }
    }
    else if (result.contains("library") && !filter->empty())
    {
        // Everything in the library that passes the filter, without AI
        playlist_tracks = GetLibraryMetadata(result["library"].as<std::string>(), force_scan, verbose);
        if (playlist_tracks.empty())
        {
            std::cerr << "Error: No audio files found in library" << std::endl;
            return EXIT_FAILURE;
        }
        if (!ApplyFilter(*filter, playlist_tracks))
        {
            return EXIT_FAILURE;
        }
        choose_after_shuffling = true;
    }
    else
    {
        std::cerr << "Error: Please specify --directory, --file, or --library with --prompt, --like, --genre, --artist or --year" << std::endl;
        std::cerr << options.help() << std::endl;
        return EXIT_FAILURE;
    }

    // Apply shuffle if requested
    if (shuffle)
    {
        std::random_device rd;
        std::mt19937 g(rd());
        // The song given with --like stays first
        std::shuffle(playlist_tracks.begin() + (result.contains("like") ? 1 : 0), playlist_tracks.end(), g);
        spdlog::info("Playlist shuffled");
    }

    if (choose_after_shuffling)
    {
        limit_artists();
        if (has_length)
        {
            playlist_tracks = CutToLength(playlist_tracks, length);
        }
    }

    if (variety.spread_artists)
    {
        playlist_tracks = SpreadArtists(playlist_tracks, result.contains("like") ? 1 : 0);
        if (HasArtistTwiceInARow(playlist_tracks))
        {
            std::cerr << "Warning: Too many tracks by one artist to keep them all apart" << std::endl;
        }
    }

    if (has_length)
    {
        if (playlist_tracks.empty())
        {
            std::cerr << "Error: No tracks fit in " << DescribePlayingTime(length.duration_ms) << std::endl;
            return EXIT_FAILURE;
        }
        if (IsTooShort(playlist_tracks, length))
        {
            std::cerr << "Warning: Not enough tracks to reach the length" << std::endl;
        }
        std::cerr << "Playlist: " << playlist_tracks.size() << (playlist_tracks.size() == 1 ? " track, " : " tracks, ")
                  << DescribePlayingTime(PlayingTime(playlist_tracks)) << std::endl;
    }

    // Create playlist object
    Playlist playlist = Playlist::fromTracks(playlist_tracks);

    // Output playlist
    if (save_to_file)
    {
        std::string filename = result["save"].as<std::string>();

        // Determine format from extension or default to text
        PlaylistFormat format = PlaylistFormat::TEXT;
        std::string lower = filename;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.ends_with(".m3u") || lower.ends_with(".m3u8"))
        {
            format = PlaylistFormat::M3U;
        }

        if (playlist.saveToFile(filename, format))
        {
            spdlog::info("Playlist saved to: {}", filename);
        }
        else
        {
            std::cerr << "Error: Failed to save playlist to file" << std::endl;
            return EXIT_FAILURE;
        }
    }
    else
    {
        // Output to stdout as text (just paths). Each path already ends in a
        // newline, so don't add another one after the last
        std::cout << playlist.toText() << std::flush;
        // A full disk, for example, when stdout goes to a file
        if (!std::cout)
        {
            std::cerr << "Error: Could not write the playlist" << std::endl;
            return EXIT_FAILURE;
        }
    }

    return EXIT_SUCCESS;
}

int main(int argc, char *argv[])
{
    // Report anything unexpected (filesystem, JSON, network, out of memory) as
    // an error instead of letting std::terminate abort with a core dump
    try
    {
        return Run(argc, argv);
    }
    catch (const std::exception &e)
    {
        std::cerr << "Error: " << e.what() << std::endl;
        spdlog::critical("Unhandled exception: {}", e.what());
    }
    catch (...)
    {
        std::cerr << "Error: unknown exception" << std::endl;
        spdlog::critical("Unhandled unknown exception");
    }
    return EXIT_FAILURE;
}
