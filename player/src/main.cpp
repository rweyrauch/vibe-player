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
#include "session.h"
#include "settings.h"
#include "terminal.h"
#include "text_util.h"
#include "volume_leveler.h"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdint>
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

// Fits text into a status line field exactly `columns` terminal columns wide:
// cut with "..." when too long, padded with spaces when short
std::string FixFieldString(const std::string &text, size_t columns)
{
    // Tags and file names are already cleaned when read; this keeps any stray
    // escape sequence from reaching the terminal
    return PadToColumns(SafeText(text), columns);
}

void InitializeLogger(bool verbose)
{
    namespace fs = std::filesystem;

    // Create log directory if it doesn't exist
    const char *home_env = std::getenv("HOME");
    std::string home = home_env ? home_env : ".";
    fs::path log_dir = fs::path(home) / ".cache" / "vibe-player";

    try
    {
        fs::create_directories(log_dir);

        // Create file logger
        auto log_path = log_dir / "vibe-player.log";
        auto logger = spdlog::basic_logger_mt("vibe-player", log_path.string());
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

        spdlog::info("Vibe Player started");
        spdlog::info("Log file: {}", log_path.string());
    }
    catch (const std::exception &e)
    {
        std::cerr << "Warning: Failed to initialize logger: " << e.what() << std::endl;
    }
}

// Which optional parts of the status line are shown, and how wide the title is
struct StatusLayout
{
    bool artist = false;
    bool album = false;
    bool volume = true;
    bool track = false;
    size_t title_columns = 0;
};

constexpr int kFieldColumns = 15;    // artist and album
constexpr int kTitleColumns = 30;    // the title, when there is room
constexpr int kMinTitleColumns = 12; // hide other parts before going below this

// Fits the status line into the terminal: a line that wraps would scroll the
// screen on every update. The parts that matter least go first (the album, the
// artist, the track number, the volume), then the title shrinks. columns is 0
// when the width isn't known, and everything is shown. The other arguments are
// the widths of the parts that are always whole.
StatusLayout LayOutStatus(int columns, bool has_artist, bool has_album, bool has_track,
                          int time_columns, int track_columns)
{
    StatusLayout layout{has_artist, has_album, true, has_track, kTitleColumns};
    if (columns <= 0)
    {
        return layout;
    }
    constexpr int kStateColumns = 10; // "[Playing] "
    constexpr int kVolumeColumns = 9; // "|Vol:100%"
    constexpr int kSeparator = 3;     // " - "
    const auto room_for_title = [&]()
    {
        // The last column stays free: some terminals wrap once it is written
        return columns - 1 - kStateColumns - time_columns -
               (layout.artist ? kFieldColumns + kSeparator : 0) -
               (layout.album ? kFieldColumns + kSeparator : 0) -
               (layout.volume ? kVolumeColumns : 0) - (layout.track ? track_columns : 0);
    };
    if (room_for_title() < kTitleColumns)
        layout.album = false;
    if (room_for_title() < kMinTitleColumns)
        layout.artist = false;
    if (room_for_title() < kMinTitleColumns)
        layout.track = false;
    if (room_for_title() < kMinTitleColumns)
        layout.volume = false;
    layout.title_columns = static_cast<size_t>(std::clamp(room_for_title(), 0, kTitleColumns));
    return layout;
}

void PrintStatus(AudioPlayer &player, const Playlist &playlist)
{
    const int64_t pos = player.getPosition() / 1000;
    const int64_t dur = player.getDuration() / 1000;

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

    const auto clock = [](int64_t seconds)
    {
        std::ostringstream out;
        out << std::setfill('0') << std::setw(2) << seconds / 60 << ":" << std::setw(2) << seconds % 60;
        return out.str();
    };
    const std::string position = clock(pos);
    const std::string duration = clock(dur);
    std::ostringstream number;
    number << std::setw(2) << playlist.currentIndex() + 1;
    const std::string count = std::to_string(playlist.size());

    const StatusLayout layout = LayOutStatus(
        TerminalColumns(), track.artist.has_value(), track.album.has_value(), playlist.size() > 1,
        static_cast<int>(position.size() + duration.size() + 2),             // "|01:23/03:45"
        static_cast<int>(number.str().size() + count.size() + 8));           // "|Track  3/12"

    std::cout << "\r[" << state_color << state << ansi::Reset << "] ";

    if (layout.artist)
    {
        std::cout << ansi::BoldCyan << FixFieldString(track.artist.value_or(""), kFieldColumns)
                  << ansi::Reset << " - ";
    }

    if (layout.album)
    {
        std::cout << ansi::Cyan << FixFieldString(track.album.value_or(""), kFieldColumns)
                  << ansi::Reset << " - ";
    }

    std::cout << ansi::BoldWhite << FixFieldString(track.title.value_or(track.filename), layout.title_columns)
              << ansi::Reset;

    std::cout << "|" << ansi::Green << position << ansi::Reset << "/" << ansi::Green << duration
              << ansi::Reset;

    if (layout.volume)
    {
        // Rounded: steps of 0.05 leave the volume a hair under a whole percent
        std::cout << "|Vol:" << ansi::Magenta << std::setfill(' ') << std::setw(3)
                  << std::lround(player.getVolume() * 100) << "%" << ansi::Reset;
    }

    if (layout.track)
    {
        std::cout << "|Track " << ansi::Yellow << number.str() << ansi::Reset << "/" << ansi::Yellow
                  << count << ansi::Reset;
    }

    // Clear what a longer line left behind
    std::cout << ansi::ClearToEnd << std::flush;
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
        player.seek(player.getPosition() + 10 * 1000LL);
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
bool CheckAutoAdvance(AudioPlayer &player, Playlist &playlist, RepeatMode repeat)
{
    const bool finished = player.hasFinished();
    const size_t index = playlist.currentIndex();
    size_t skipped = 0;
    const bool done = AdvanceIfFinished(player, playlist, repeat, &skipped);
    ReportSkipped(skipped);
    if (!done && (finished || playlist.currentIndex() != index))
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

static int Run(int argc, char *argv[])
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
        ("volume", "Volume to start with, 0 to 100 (default: 25)", cxxopts::value<std::string>())
        ("even-volume", "Play all tracks equally loud")
        ("resume", "Continue where either player last quit")
        ("no-interactive", "Disable interactive controls (auto-play only)")
        ("verbose", "Display status and debug information")
        ("version", "Print the version")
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

    if (result.contains("help"))
    {
        std::cout << options.help() << "\nYour usual options can go in ~/.config/vibe-player/settings.conf" << std::endl;
        return EXIT_SUCCESS;
    }

    if (result.contains("version"))
    {
        std::cout << "vibe-player " VIBE_PLAYER_VERSION << std::endl;
        return EXIT_SUCCESS;
    }

    if (!result.unmatched().empty())
    {
        std::cerr << "Error: Unexpected argument '" << SafeText(result.unmatched().front())
                  << "' (only one playlist file can be given)" << std::endl;
        return EXIT_FAILURE;
    }

    const bool stdin_mode = result.contains("stdin");
    const bool file_mode = result.contains("file");
    const bool resume = result.contains("resume");
    const bool interactive = !result.contains("no-interactive");
    const bool verbose = result.contains("verbose");

    // A playlist file, --stdin and --file each name what to play: refuse more
    // than one rather than silently ignoring all but the first
    if ((stdin_mode ? 1 : 0) + (file_mode ? 1 : 0) + (result.contains("playlist") ? 1 : 0) > 1)
    {
        std::cerr << "Error: Give only one of a playlist file, --stdin or --file" << std::endl;
        return EXIT_FAILURE;
    }
    if (resume && file_mode)
    {
        std::cerr << "Error: --resume continues a playlist, so it can't be used with --file" << std::endl;
        return EXIT_FAILURE;
    }

    // The usual options are in the settings file; those given here go first
    std::string settings_error;
    const std::optional<Settings> settings = Settings::load(settings_error);
    if (!settings)
    {
        std::cerr << "Error in " << settings_error << std::endl;
        return EXIT_FAILURE;
    }
    const auto given = [&result](const char *name)
    { return result.contains(name) ? std::optional(result[name].as<std::string>()) : std::nullopt; };
    const auto given_switch = [&result](const char *name, const char *on, const char *off)
    { return result.contains(name) ? std::optional<std::string>(result[name].as<bool>() ? on : off) : std::nullopt; };

    const OptionValue volume_option = settings->choose("volume", given("volume"), "25");
    const std::optional<float> volume = ParseVolume(volume_option.value);
    if (!volume)
    {
        std::cerr << "Error: " << volume_option.source << " must be a whole number from 0 to 100" << std::endl;
        return EXIT_FAILURE;
    }
    const OptionValue even_option = settings->choose("even-volume", given_switch("even-volume", "on", "off"), "off");
    const std::optional<bool> even_volume = ParseSwitch(even_option.value);
    if (!even_volume)
    {
        std::cerr << "Error: " << even_option.source << " must be on or off" << std::endl;
        return EXIT_FAILURE;
    }
    const OptionValue repeat_option = settings->choose("repeat", given_switch("repeat", "all", "off"), "off");
    const std::optional<RepeatMode> usual_repeat = ParseRepeat(repeat_option.value);
    if (!usual_repeat)
    {
        std::cerr << "Error: " << repeat_option.source << " must be off, all or one" << std::endl;
        return EXIT_FAILURE;
    }
    // There is no key here to stop repeating one track, so that is left out
    RepeatMode repeat = *usual_repeat == RepeatMode::All ? RepeatMode::All : RepeatMode::Off;

    // Initialize logger
    InitializeLogger(verbose);

    // Load playlist
    std::optional<Playlist> playlist_opt;
    std::string source;             // the playlist file, for the saved session
    std::optional<Session> session; // to go on with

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
    else if (result.contains("playlist"))
    {
        // Playlist file mode
        std::string playlist_file = result["playlist"].as<std::string>();
        playlist_opt = Playlist::fromFile(playlist_file);
        source = std::filesystem::absolute(playlist_file).lexically_normal().string();
        if (!playlist_opt)
        {
            std::cerr << "Error: Failed to load playlist from file: " << SafeText(playlist_file) << std::endl;
            return EXIT_FAILURE;
        }
    }
    else
    {
        session = ChooseSession(resume, /*may_ask=*/interactive);
        if (!session)
        {
            if (!resume)
            {
                std::cout << options.help() << std::endl;
            }
            return EXIT_FAILURE;
        }
        source = session->source;
        playlist_opt = Playlist::fromPaths(session->paths);
        if (!playlist_opt)
        {
            return EXIT_FAILURE;
        }
    }

    Playlist playlist = *playlist_opt;

    // Extract metadata for all tracks upfront (for text-based playlists)
    playlist.extractAllMetadata();

    if (playlist.empty())
    {
        std::cerr << "Error: Playlist is empty" << std::endl;
        return EXIT_FAILURE;
    }

    // Go to where the session was, if it is of this playlist
    if (resume && !session)
    {
        session = LoadSession();
    }
    if (session && !MatchSession(*session, source, playlist))
    {
        session.reset();
    }
    const size_t resume_index = playlist.currentIndex();

    std::optional<VolumeLeveler> leveler;
    AudioPlayer player;
    player.setVolume(*volume);
    if (*even_volume)
    {
        player.setLeveler(&leveler.emplace());
    }

    // Setup signal handlers
    atexit(Cleanup);
    signal(SIGINT, SignalHandler);
    signal(SIGTERM, SignalHandler);
    signal(SIGHUP, SignalHandler); // The terminal was closed

    // Load the first track that can be played
    size_t skipped_at_start = 0;
    if (!LoadFirstPlayable(player, playlist, session.has_value(), &skipped_at_start))
    {
        std::cerr << "Error: None of the tracks could be loaded (details in ~/.cache/vibe-player/vibe-player.log)"
                  << std::endl;
        return EXIT_FAILURE;
    }
    ReportSkipped(skipped_at_start);
    if (session)
    {
        if (playlist.currentIndex() == resume_index)
        {
            player.seek(session->position_ms);
        }
        if (!result.contains("repeat"))
        {
            repeat = session->repeat == RepeatMode::All ? RepeatMode::All : RepeatMode::Off;
        }
    }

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
    bool ended = false; // the playlist has been played to its end
    size_t saved_index = playlist.currentIndex();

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
            // Every key typed since the last time, so held keys don't pile up
            for (int ch = ReadKey(); ch != kNoKey && running; ch = ReadKey())
            {
                HandleCommand(ch, player, playlist, running);
            }
        }

        // Check for auto-advance and playlist end
        if (CheckAutoAdvance(player, playlist, repeat))
        {
            // Playlist has ended, exit
            running = false;
            ended = true;
        }
        else if (!file_mode && playlist.currentIndex() != saved_index)
        {
            // Also save at each new track, in case the player can't at the end
            saved_index = playlist.currentIndex();
            SaveSession(CurrentSession(source, playlist, player, repeat));
        }

        // Sleep briefly to avoid busy waiting
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    // Remember where to go on next time. A single file leaves the last playlist's
    // session alone.
    if (!file_mode)
    {
        if (ended)
        {
            ClearSession();
        }
        else
        {
            SaveSession(CurrentSession(source, playlist, player, repeat));
        }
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

int main(int argc, char *argv[])
{
    // Report anything unexpected (filesystem, out of memory) as an error. Left
    // uncaught it would call std::terminate, which skips Cleanup and leaves the
    // terminal without echo.
    try
    {
        return Run(argc, argv);
    }
    catch (const std::exception &e)
    {
        Cleanup();
        std::cerr << "Error: " << SafeText(e.what()) << std::endl;
        spdlog::critical("Unhandled exception: {}", SafeText(e.what()));
    }
    catch (...)
    {
        Cleanup();
        std::cerr << "Error: unknown exception" << std::endl;
        spdlog::critical("Unhandled unknown exception");
    }
    return EXIT_FAILURE;
}
