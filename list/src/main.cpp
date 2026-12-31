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
#include "chat_screen.h"
#include "chat_session.h"
#include "playlist_length.h"
#include "playlist_maker.h"
#include "reporter.h"
#include "settings.h"
#include "tag_filter.h"
#include "theme.h"
#include "variety.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <cxxopts.hpp>
#include <unistd.h>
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

// Reads --theme or the theme in the settings file: a built-in theme, or nothing inside for
// the terminal's colors. Prints an error and returns nothing if there is no such theme.
static std::optional<std::optional<Theme>> ReadTheme(const cxxopts::ParseResult &result)
{
    std::string problem;
    const std::optional<Settings> settings = Settings::load(problem);
    if (!settings)
    {
        std::cerr << "Error: " << problem << std::endl;
        return std::nullopt;
    }
    const std::optional<std::string> given =
        result.contains("theme") ? std::optional(result["theme"].as<std::string>()) : std::nullopt;
    const OptionValue option = settings->choose("theme", given, kTerminalTheme);
    std::string name = option.value;
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::optional<Theme> theme = BuiltInTheme(name);
    if (!theme && name != kTerminalTheme)
    {
        std::cerr << "Error: " << option.source << " must be " << ThemeChoices() << std::endl;
        return std::nullopt;
    }
    return std::optional(theme);
}

static int RunChat(std::unique_ptr<AIBackend> backend, std::vector<TrackMetadata> library, ChatOptions options,
                   const std::string &first_message, const std::optional<Theme> &theme,
                   const std::string &answer_file)
{
    ChatSession session(std::move(backend), std::move(library), std::move(options));
    session.submit(first_message);
    if (!RunChatScreen(session, theme))
    {
        std::cerr << "Error: This terminal can't show the chat" << std::endl;
        return EXIT_FAILURE;
    }
    if (const std::optional<std::string> file = session.fileForPlayer(); file && !answer_file.empty())
    {
        std::ofstream out(answer_file, std::ios::binary);
        out << *file;
        if (!out.flush())
        {
            std::cerr << "Error: Could not write " << SafeText(answer_file) << std::endl;
            return EXIT_FAILURE;
        }
    }
    if (const std::string cost = session.cost(); !cost.empty())
    {
        std::cerr << "Estimated cost of this chat: " << cost << std::endl;
    }
    return EXIT_SUCCESS;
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
        ("refine", "Change this playlist file with AI, as --prompt says", cxxopts::value<std::string>())
        ("tui", "Make and change a playlist in a full-screen chat")
        ("for-player", "With --tui, when started by tui-player: write the name of the playlist file to play to this file", cxxopts::value<std::string>())
        ("theme", "Colors of the chat: " + ThemeChoices(), cxxopts::value<std::string>())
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
        ("relative", "Save paths relative to the playlist file, so that it can move along with the music")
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

    const bool use_chat = result.contains("tui");
    std::optional<Theme> theme;
    if (use_chat)
    {
        if (result.contains("file") || result.contains("input") || result.contains("directory") ||
            result.contains("like"))
        {
            std::cerr << "Error: --tui can't be used with --directory, --file or --like" << std::endl;
            return EXIT_FAILURE;
        }
        const auto chosen = ReadTheme(result);
        if (!chosen)
        {
            return EXIT_FAILURE;
        }
        theme = *chosen;
    }
    else if (result.contains("theme"))
    {
        std::cerr << "Error: --theme only works with --tui" << std::endl;
        return EXIT_FAILURE;
    }

    if (result.contains("for-player") && !use_chat)
    {
        std::cerr << "Error: --for-player only works with --tui" << std::endl;
        return EXIT_FAILURE;
    }

    if (result.contains("refine"))
    {
        if (result.contains("file") || result.contains("input") || result.contains("directory") ||
            result.contains("like"))
        {
            std::cerr << "Error: --refine can't be used with --directory, --file or --like" << std::endl;
            return EXIT_FAILURE;
        }
        if (!result.contains("prompt") && !use_chat)
        {
            std::cerr << "Error: --refine needs --prompt to say what to change" << std::endl;
            return EXIT_FAILURE;
        }
    }

    if (result.contains("relative") && !result.contains("save") && !use_chat)
    {
        std::cerr << "Error: --relative needs --save, as the paths are relative to the saved file" << std::endl;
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

    // The usual library and AI backend can be in the settings file
    const bool use_ai = result.contains("prompt") || result.contains("like") || use_chat;
    const bool use_library = use_ai || (!filter->empty() && !result.contains("directory"));
    std::string library_path = result.contains("library") ? result["library"].as<std::string>() : "";
    std::string backend_type = result["ai-backend"].as<std::string>();
    if (use_library)
    {
        std::string problem;
        const std::optional<Settings> settings = Settings::load(problem);
        if (!settings)
        {
            std::cerr << "Error: " << problem << std::endl;
            return EXIT_FAILURE;
        }
        if (!result.contains("library"))
        {
            library_path = ExpandHome(settings->choose("library", std::nullopt, "").value);
        }
        backend_type = settings->choose("ai-backend", result.contains("ai-backend") ? std::optional(backend_type) : std::nullopt,
                                        backend_type).value;
    }

    const bool force_scan = result.contains("force-scan");
    const bool verbose = result.contains("verbose");
    const bool save_to_file = result.contains("save");
    const bool relative_paths = result.contains("relative");

    // Initialize logger
    InitializeLogger(verbose);

    PlaylistRequest request;
    request.length = length;
    request.variety = variety;
    request.shuffle = result.contains("shuffle");
    request.verbose = verbose;
    // Only M3U files have them
    request.reasons = save_to_file && FormatForFile(result["save"].as<std::string>()) == PlaylistFormat::M3U;

    const Reporter reporter; // to stderr
    std::vector<TrackMetadata> library; // what to choose from
    std::unique_ptr<AIBackend> backend;
    std::vector<std::string> prompts; // that the playlist was made from

    // AI Playlist mode
    if (use_ai)
    {
        if (library_path.empty() && result.contains("for-player"))
        {
            // The user hasn't typed any options
            std::cerr << "Error: The chat needs to know where your music is. Add a line such as library = ~/Music to "
                      << SafeText(SettingsPath()) << std::endl;
            return EXIT_FAILURE;
        }
        if (library_path.empty())
        {
            std::cerr << "Error: --library required with " << (use_chat ? "--tui" : result.contains("like") ? "--like" : "--prompt")
                      << ", or a line such as library = ~/Music in " << SafeText(SettingsPath()) << std::endl;
            return EXIT_FAILURE;
        }

        if (use_chat && (isatty(STDIN_FILENO) == 0 || isatty(STDOUT_FILENO) == 0))
        {
            std::cerr << "Error: --tui needs a terminal, and can't read or write a pipe" << std::endl;
            return EXIT_FAILURE;
        }

        // The API requests are JSON, which has to be valid UTF-8
        if (result.contains("prompt"))
        {
            request.prompt = SanitizeUtf8(result["prompt"].as<std::string>());
        }

        // The song to find more like. It doesn't have to be in the library.
        if (result.contains("like"))
        {
            const std::string like_path = MetadataCache::normalizeLibraryPath(result["like"].as<std::string>());
            request.like = MetadataExtractor::extract(like_path, verbose);
            if (!request.like)
            {
                std::cerr << "Error: Failed to extract metadata from file: " << SafeText(like_path) << std::endl;
                return EXIT_FAILURE;
            }
        }

        // Read before the library, which can take a while
        std::optional<Playlist> to_refine;
        if (result.contains("refine"))
        {
            to_refine = Playlist::fromFile(result["refine"].as<std::string>());
            if (!to_refine)
            {
                return EXIT_FAILURE;
            }
        }

        if (use_chat)
        {
            std::cerr << "Reading the library..." << std::endl;
        }
        library = LoadLibrary(library_path, force_scan, verbose);
        if (library.empty())
        {
            std::cerr << "Error: No audio files found in library" << std::endl;
            return EXIT_FAILURE;
        }

        if (to_refine)
        {
            std::optional<std::vector<TrackMetadata>> tracks = TracksToRefine(*to_refine, library, *filter, reporter);
            if (!tracks)
            {
                return EXIT_FAILURE;
            }
            request.refine = std::move(*tracks);
            prompts = to_refine->prompts();
        }

        ChatOptions chat;
        std::vector<TrackMetadata> whole_library; // The chat can change the filters
        if (use_chat)
        {
            whole_library = library;
        }

        // The backend, and what is added to reach a length, only see these
        if (!ApplyFilter(*filter, library, reporter))
        {
            return EXIT_FAILURE;
        }

        BackendOptions backend_options;
        backend_options.type = backend_type;
        backend_options.claude_model = result["claude-model"].as<std::string>();
        backend_options.chatgpt_model = result["chatgpt-model"].as<std::string>();
        backend_options.llama_model_path = result.contains("ai-model") ? result["ai-model"].as<std::string>() : "";
        backend_options.llama_context_size = result["ai-context-size"].as<int>();
        backend_options.llama_threads = result["ai-threads"].as<int>();
        backend = CreateBackend(backend_options, reporter);
        if (!backend)
        {
            return EXIT_FAILURE;
        }

        if (use_chat)
        {
            const std::string first_message = std::exchange(request.prompt, "");
            chat.playlist = std::exchange(request.refine, {});
            chat.requests = std::move(prompts);
            chat.rules.length = length;
            chat.rules.variety = variety;
            for (const cxxopts::KeyValue &option : result.arguments())
            {
                if (option.key() == "genre" || option.key() == "artist" || option.key() == "year")
                {
                    (option.key() == "genre" ? chat.rules.genres : option.key() == "artist" ? chat.rules.artists : chat.rules.years)
                        .push_back(option.value());
                }
            }
            chat.shuffle = request.shuffle;
            chat.verbose = verbose;
            chat.backend = backend_options;
            chat.file = save_to_file ? result["save"].as<std::string>() : "";
            chat.relative_paths = relative_paths;
            const std::string answer_file = result.contains("for-player") ? result["for-player"].as<std::string>() : "";
            chat.file_for_player = answer_file.empty() ? "" : answer_file + ".m3u";
            return RunChat(std::move(backend), std::move(whole_library), std::move(chat), first_message, theme, answer_file);
        }

        if (request.like)
        {
            const TrackMetadata &like = *request.like;
            prompts.push_back("Songs like " + like.title.value_or(like.filename) +
                              (like.artist ? " by " + *like.artist : ""));
        }
        if (!request.prompt.empty())
        {
            prompts.push_back(request.prompt);
        }
    }
    else if (result.contains("directory"))
    {
        // Directory mode. Make the path absolute so the playlist's paths are
        // too: the players resolve relative paths against the playlist's
        // folder (or their own, for --stdin), not the folder this ran in
        std::string dir_path = MetadataCache::normalizeLibraryPath(result["directory"].as<std::string>());

        spdlog::info("Scanning directory and extracting metadata...");
        library = MetadataExtractor::extractFromDirectory(dir_path, true, verbose);

        if (library.empty())
        {
            std::cerr << "No audio files found in directory: " << SafeText(dir_path) << std::endl;
            return EXIT_FAILURE;
        }

        spdlog::info("Found {} audio file(s) in directory", library.size());
        if (!ApplyFilter(*filter, library, reporter))
        {
            return EXIT_FAILURE;
        }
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
            library.push_back(*metadata);
        }
        else
        {
            std::cerr << "Error: Failed to extract metadata from file: " << SafeText(file_path) << std::endl;
            return EXIT_FAILURE;
        }
    }
    else if (!library_path.empty() && !filter->empty())
    {
        // Everything in the library that passes the filter, without AI
        library = LoadLibrary(library_path, force_scan, verbose);
        if (library.empty())
        {
            std::cerr << "Error: No audio files found in library" << std::endl;
            return EXIT_FAILURE;
        }
        if (!ApplyFilter(*filter, library, reporter))
        {
            return EXIT_FAILURE;
        }
    }
    else
    {
        std::cerr << "Error: Please specify --directory, --file, or --library with --prompt, --like, --genre, --artist or --year" << std::endl;
        std::cerr << options.help() << std::endl;
        return EXIT_FAILURE;
    }

    const std::optional<std::vector<TrackMetadata>> tracks = MakePlaylist(backend.get(), library, request, reporter);
    if (!tracks)
    {
        return EXIT_FAILURE;
    }

    // Create playlist object
    Playlist playlist = Playlist::fromTracks(*tracks);
    playlist.setPrompts(std::move(prompts));

    // Output playlist
    if (save_to_file)
    {
        std::string filename = result["save"].as<std::string>();

        if (playlist.saveToFile(filename, FormatForFile(filename), relative_paths))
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
