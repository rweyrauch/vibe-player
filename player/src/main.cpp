/*
 * vibe-player
 * player/src/main.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "player.h"
#include "metadata.h"
#include "playlist.h"
#include "playback.h"
#include "terminal.h"
#include "text_util.h"

#include <csignal>
#include <cstring>

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#include <cxxopts.hpp>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>

volatile sig_atomic_t signal_received = 0;

void SignalHandler(int signum)
{
    signal_received = signum;
}

void Cleanup()
{
    SetRawMode(false);
}

void PrintHelp()
{
    std::cout << "\nCommands:\n"
              << "space - Play/Pause\n"
              << "  s   - Stop\n"
              << "  u   - Pause\n"
              << "  +   - Volume up\n"
              << "  -   - Volume down\n"
              << "  f   - Forward 10s\n"
              << "right - Forward 10s\n"
              << "  b   - Back 10s\n"
              << " left - Back 10s\n"
              << "  n   - Next track\n"
              << "  p   - Previous track\n"
              << "  h   - Help\n"
              << "  q  - Quit\n"
              << std::endl;
}

std::string TruncateString(const std::string &str, size_t maxLength)
{
    // If the string is already short enough, return it as-is
    if (str.length() <= maxLength)
    {
        return str;
    }

    // If maxLength is too small to include ellipsis, just return the truncated string
    if (maxLength < 3)
    {
        return str.substr(0, maxLength);
    }

    // Truncate and append ellipsis
    return str.substr(0, maxLength - 3) + "...";
}

std::string FixFieldString(const std::string &text, size_t maxLength, char padChar = ' ')
{
    // Tags and file names are already cleaned when read; this keeps any stray
    // escape sequence from reaching the terminal
    const std::string str = SafeText(text);

    // If the string is longer than maxLength, truncate it
    if (str.length() > maxLength)
    {
        // If maxLength is too small to include ellipsis, just return the truncated string
        if (maxLength < 3)
        {
            return str.substr(0, maxLength);
        }

        // Truncate and append ellipsis
        return str.substr(0, maxLength - 3) + "...";
    }

    // If the string is shorter than maxLength, pad it
    if (str.length() < maxLength)
    {
        return str + std::string(maxLength - str.length(), padChar);
    }

    // If the string is exactly maxLength, return it as-is
    return str;
}

void InitializeLogger(bool verbose)
{
    namespace fs = std::filesystem;

    // Create log directory if it doesn't exist
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : ".";
    fs::path log_dir = fs::path(home) / ".cache" / "vibe-player";

    try
    {
        fs::create_directories(log_dir);

        // Create file logger
        auto log_path = log_dir / "vibe-player.log";
        auto logger = spdlog::basic_logger_mt("vibe-player", log_path.string());
        spdlog::set_default_logger(logger);

        // Set log level based on verbose flag
        if (verbose)
        {
            spdlog::set_level(spdlog::level::debug);
            spdlog::info("Verbose logging enabled");
        }
        else
        {
            spdlog::set_level(spdlog::level::info);
        }

        spdlog::info("Vibe Player started");
        spdlog::info("Log file: {}", log_path.string());
    }
    catch (const std::exception &e)
    {
        std::cerr << "Warning: Failed to initialize logger: " << e.what() << std::endl;
    }
}

void PrintStatus(AudioPlayer &player, const Playlist &playlist)
{
    int pos = player.getPosition();
    int dur = player.getDuration();
    float vol = player.getVolume();

    std::string state;
    std::string state_color;
    if (player.isPlaying())
    {
        state = "Playing";
        state_color = ansi::BoldGreen;
    }
    else if (player.isPaused())
    {
        state = "Paused ";
        state_color = ansi::BoldYellow;
    }
    else
    {
        state = "Stopped";
        state_color = ansi::BoldRed;
    }

    const TrackMetadata &track = playlist.current();

    // Print state with color
    std::cout << "\r[" << state_color << state << ansi::Reset << "] ";

    // Print artist in  bold cyan
    if (track.artist)
    {
        std::cout << ansi::BoldCyan << FixFieldString(*track.artist, 15) << ansi::Reset << " - ";
    }

    // Print album in cyan
    if (track.album)
    {
        std::cout << ansi::Cyan << FixFieldString(*track.album, 15) << ansi::Reset << " - ";
    }

    // Print title/filename in bold white
    if (track.title)
    {
        std::cout << ansi::BoldWhite << FixFieldString(*track.title, 30) << ansi::Reset;
    }
    else
    {
        std::cout << ansi::BoldWhite << FixFieldString(track.filename, 30) << ansi::Reset;
    }

    // Print time in green
    std::cout << "|" << ansi::Green
              << std::setfill('0') << std::setw(2) << (pos / 60000) << ":"
              << std::setw(2) << ((pos / 1000) % 60) << ansi::Reset
              << "/" << ansi::Green
              << std::setw(2) << ((dur / 1000) / 60) << ":"
              << std::setw(2) << ((dur / 1000) % 60) << ansi::Reset;

    // Print volume in magenta
    std::cout << "|Vol:" << ansi::Magenta << std::setfill(' ') << std::setw(3)
              << (int)(vol * 100) << "%" << ansi::Reset;

    // Print track number in yellow
    if (playlist.size() > 1)
    {
        std::cout << "|Track " << ansi::Yellow << std::setfill(' ') << std::setw(2)
                  << (playlist.currentIndex() + 1) << ansi::Reset << "/" << ansi::Yellow
                  << playlist.size() << ansi::Reset;
    }

    std::cout << "     " << std::flush;
}

// Tells the user that unreadable tracks were passed over; details are in the log
void ReportSkipped(size_t skipped)
{
    if (skipped > 0)
    {
        std::cout << "\nSkipped " << skipped << " unreadable track" << (skipped == 1 ? "" : "s")
                  << " (details in ~/.cache/vibe-player/vibe-player.log)" << std::endl;
    }
}

bool HandleCommand(int ch,
                   AudioPlayer &player,
                   Playlist &playlist,
                   bool &running)
{
    // Arrow keys arrive as codes above 255 (see ReadKey), so only fold ASCII letters
    const int cmd = (ch >= 0 && ch < 128) ? std::tolower(ch) : ch;
    switch (cmd)
    {
    case 'q':
        running = false;
        break;
    case 'h':
        PrintHelp();
        break;
    case 's':
        player.stop();
        break;
    case 'u':
        player.pause();
        break;
    case ' ':
        if (player.isPlaying())
        {
            player.pause();
        }
        else
        {
            player.play();
        }
        break;
    case '+':
        player.setVolume(std::min(1.0f, player.getVolume() + 0.05f));
        break;
    case '-':
        player.setVolume(std::max(0.0f, player.getVolume() - 0.05f));
        break;
    case 'f':
    case kKeyRight:
        player.seek(player.getPosition() + 10 * 1000);
        break;
    case 'b':
    case kKeyLeft:
        player.seek(std::max(0LL, player.getPosition() - 10 * 1000LL));
        break;
    case 'n':
        if (playlist.hasNext())
        {
            size_t skipped = 0;
            JumpToTrack(player, playlist, playlist.currentIndex() + 1, +1, &skipped);
            ReportSkipped(skipped);
        }
        break;
    case 'p':
        if (playlist.hasPrevious())
        {
            size_t skipped = 0;
            JumpToTrack(player, playlist, playlist.currentIndex() - 1, -1, &skipped);
            ReportSkipped(skipped);
        }
        break;
    default:
        break;
    }
    return running;
}

// Starts the next track once the current one has played to its end.
// Returns true when there is nothing left to play.
bool CheckAutoAdvance(AudioPlayer &player, Playlist &playlist, bool repeat)
{
    if (!player.hasFinished())
    {
        return false;
    }
    size_t skipped = 0;
    const bool done = AdvanceIfFinished(player, playlist, repeat, &skipped);
    ReportSkipped(skipped);
    if (!done)
    {
        std::cout << "\n";
    }
    return done;
}

std::string readStdin()
{
    std::stringstream buffer;
    buffer << std::cin.rdbuf();
    return buffer.str();
}

int main(int argc, char *argv[])
{
    // Parse command line arguments using cxxopts
    cxxopts::Options options("vibe-player",
                             "Vibe Player - Play audio playlists");

    // clang-format off
    options.add_options()
        ("playlist", "Playlist file to play", cxxopts::value<std::string>())
        ("f,file", "Play a single audio file", cxxopts::value<std::string>())
        ("stdin", "Read playlist from stdin")
        ("r,repeat", "Repeat playlist")
        ("no-interactive", "Disable interactive controls (auto-play only)")
        ("verbose", "Display status and debug information")
        ("h,help", "Print usage");
    // clang-format on

    options.parse_positional({"playlist"});
    options.positional_help("<playlist_file>");

    cxxopts::ParseResult result;
    try
    {
        result = options.parse(argc, argv);
    }
    catch (const cxxopts::exceptions::exception &e)
    {
        std::cerr << "Error parsing options: " << e.what() << std::endl;
        std::cout << options.help() << std::endl;
        return EXIT_FAILURE;
    }

    if (result.count("help"))
    {
        std::cout << options.help() << std::endl;
        return EXIT_SUCCESS;
    }

    const bool repeat = result.count("repeat") > 0;
    const bool stdin_mode = result.count("stdin") > 0;
    const bool file_mode = result.count("file") > 0;
    const bool interactive = result.count("no-interactive") == 0;
    const bool verbose = result.count("verbose") > 0;

    // A playlist file, --stdin and --file each name what to play: refuse more
    // than one rather than silently ignoring all but the first
    if ((stdin_mode ? 1 : 0) + (file_mode ? 1 : 0) + (result.count("playlist") ? 1 : 0) > 1)
    {
        std::cerr << "Error: Give only one of a playlist file, --stdin or --file" << std::endl;
        return EXIT_FAILURE;
    }

    // Initialize logger
    InitializeLogger(verbose);

    // Load playlist
    std::optional<Playlist> playlist_opt;

    if (stdin_mode)
    {
        // Read from stdin
        std::string content = readStdin();

        playlist_opt = Playlist::fromText(content, "", "stdin");

        if (!playlist_opt)
        {
            std::cerr << "Error: Failed to parse playlist from stdin" << std::endl;
            return EXIT_FAILURE;
        }

        // Reopen stdin to /dev/tty for keyboard input in interactive mode
        if (interactive)
        {
            if (!freopen("/dev/tty", "r", stdin))
            {
                std::cerr << "Warning: Could not reopen stdin for keyboard input" << std::endl;
            }
        }
    }
    else if (file_mode)
    {
        // Single file mode
        std::string filepath = result["file"].as<std::string>();
        auto metadata = MetadataExtractor::extract(filepath, false);
        if (!metadata)
        {
            std::cerr << "Error: Failed to extract metadata from file: " << SafeText(filepath) << std::endl;
            return EXIT_FAILURE;
        }
        playlist_opt = Playlist::fromTracks({*metadata});
    }
    else if (result.count("playlist"))
    {
        // Playlist file mode
        std::string playlist_file = result["playlist"].as<std::string>();
        playlist_opt = Playlist::fromFile(playlist_file);
        if (!playlist_opt)
        {
            std::cerr << "Error: Failed to load playlist from file: " << SafeText(playlist_file) << std::endl;
            return EXIT_FAILURE;
        }
    }
    else
    {
        std::cerr << "Error: Please specify a playlist file, --stdin, or --file" << std::endl;
        std::cout << options.help() << std::endl;
        return EXIT_FAILURE;
    }

    Playlist playlist = *playlist_opt;

    // Extract metadata for all tracks upfront (for text-based playlists)
    playlist.extractAllMetadata();

    if (playlist.empty())
    {
        std::cerr << "Error: Playlist is empty" << std::endl;
        return EXIT_FAILURE;
    }

    AudioPlayer player;

    // Setup signal handlers
    atexit(Cleanup);
    signal(SIGINT, SignalHandler);
    signal(SIGTERM, SignalHandler);

    // Load the first track that can be played
    size_t skipped_at_start = 0;
    if (!LoadFirstPlayable(player, playlist, false, &skipped_at_start))
    {
        std::cerr << "Error: None of the tracks could be loaded (details in ~/.cache/vibe-player/vibe-player.log)"
                  << std::endl;
        return EXIT_FAILURE;
    }
    ReportSkipped(skipped_at_start);

    std::cout << "\nVibe Player - " << playlist.size() << " track(s)";
    if (interactive)
    {
        std::cout << " - Press 'h' for help, 'q' to quit\n"
                  << std::endl;
    }
    else
    {
        std::cout << " - Auto-play mode\n"
                  << std::endl;
    }

    // Main event loop
    bool running = true;

    if (interactive)
    {
        SetRawMode(true);
    }

    // Start playing automatically
    player.play();

    while (running && !signal_received)
    {
        // Print status
        PrintStatus(player, playlist);

        // Check for input (only in interactive mode)
        if (interactive)
        {
            int ch;
            if ((ch = ReadKey()) != kNoKey)
            {
                HandleCommand(ch, player, playlist, running);
            }
        }

        // Check for auto-advance and playlist end
        if (CheckAutoAdvance(player, playlist, repeat))
        {
            // Playlist has ended, exit
            running = false;
        }

        // Sleep briefly to avoid busy waiting
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::cout << std::endl;

    // Restore stdin to blocking mode
    if (interactive)
    {
        SetRawMode(false);
    }

    player.cleanup();

    return EXIT_SUCCESS;
}
