/*
 * vibe-player
 * tui_player/src/main.cpp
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
#include "log_tail.h"
#include "lyrics.h"
#include "playlist_search.h"
#include "playlist_view.h"
#include "spectrum.h"
#include "theme.h"
#include "track_info.h"
#include "text_util.h"

#include <csignal>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include <cxxopts.hpp>
#include <notcurses/notcurses.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>

// TagLib includes for album art extraction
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

// Where the lyrics go relative to the album art. The user picks a preference
// ('v' or --lyrics-layout); Beside falls back to Over when the terminal is too
// narrow for both side by side.
enum class LyricsLayout
{
    Beside, // album art on the left, lyrics panel on the right
    Over,   // lyrics drawn over the album art
};

// How the lyrics are drawn right now
enum class LyricsStyle
{
    Panel,   // bordered, opaque panel (beside the art, or when there is no art)
    Overlay, // transparent plane over the art: only the lyric lines get a backdrop
};

// A key or mouse button that was pressed
struct KeyPress
{
    char32_t id = 0; // the character, or one of notcurses' NCKEY_ values
    // For the mouse, the place on the screen
    int row = 0;
    int column = 0;
    std::string text; // what the key types, if anything
};

// A search in the playlist, while the user types it
struct ActiveSearch
{
    PlaylistSearch search;
    // To go back to when it is canceled
    PlaylistPosition position;
    bool show_playlist = false;
    bool show_lyrics = false;
};

// Structure to hold all UI planes
struct UIPlanes {
    struct ncplane* stdplane = nullptr;
    struct ncplane* status_plane = nullptr;
    struct ncplane* popup_plane = nullptr; // the help or the song info
    struct ncplane* art_plane = nullptr;
    struct ncplane* spectrum_plane = nullptr; // between the album art and the status, while it is on
    struct ncvisual* album_art_visual = nullptr;
    struct ncplane* playlist_plane = nullptr;
    struct ncplane* lyrics_plane = nullptr;
    LyricsStyle lyrics_style = LyricsStyle::Panel; // what lyrics_plane was created for
    struct ncplane* log_plane = nullptr; // covers the whole screen
};

// Parse blitter name from command-line string; nullopt if it isn't one
std::optional<ncblitter_e> ParseBlitter(const std::string& blitter_name) {
    std::string lower = blitter_name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

    if (lower == "default" || lower == "auto") {
        return NCBLIT_DEFAULT;
    } else if (lower == "ascii" || lower == "1x1") {
        return NCBLIT_1x1;
    } else if (lower == "half" || lower == "2x1") {
        return NCBLIT_2x1;
    } else if (lower == "quad" || lower == "quadrant" || lower == "2x2") {
        return NCBLIT_2x2;
    } else if (lower == "sextant" || lower == "sex" || lower == "3x2") {
        return NCBLIT_3x2;
    } else if (lower == "braille") {
        return NCBLIT_BRAILLE;
    } else if (lower == "pixel" || lower == "sixel" || lower == "kitty") {
        return NCBLIT_PIXEL;
    } else {
        return std::nullopt;
    }
}

// Get human-readable name for blitter
const char* BlitterName(ncblitter_e blitter) {
    switch (blitter) {
        case NCBLIT_DEFAULT: return "default";
        case NCBLIT_1x1: return "ascii (1x1)";
        case NCBLIT_2x1: return "half-block (2x1)";
        case NCBLIT_2x2: return "quadrant (2x2)";
        case NCBLIT_3x2: return "sextant (3x2)";
        case NCBLIT_BRAILLE: return "braille";
        case NCBLIT_PIXEL: return "pixel";
        default: return "unknown";
    }
}

// Whether the terminal has the Kitty graphics protocol (kitty, Ghostty and others)
bool HasKittyGraphics(const struct notcurses* context) {
    switch (notcurses_check_pixel_support(context)) {
        case NCPIXEL_KITTY_STATIC:
        case NCPIXEL_KITTY_ANIMATED:
        case NCPIXEL_KITTY_SELFREF:
            return true;
        default:
            return false;
    }
}

// Picks the blitter for --blitter default: real pixels where the terminal has
// Kitty graphics, else what notcurses picks, which is never pixels. Sixel is
// left to --blitter pixel: it has fewer colors and is slow to redraw.
ncblitter_e ResolveBlitter(const struct notcurses* context, ncblitter_e requested) {
    if (requested == NCBLIT_DEFAULT && HasKittyGraphics(context)) {
        return NCBLIT_PIXEL;
    }
    return requested;
}

// Try to blit with fallback support
struct ncplane* BlitWithFallback(struct notcurses* nc, struct ncvisual* visual,
                                 struct ncvisual_options* vopts, ncblitter_e preferred_blitter) {
    // Fallback chain: try preferred, then degrade gracefully
    ncblitter_e fallback_chain[] = {
        preferred_blitter,
        NCBLIT_2x2,      // Quadrant (good compatibility)
        NCBLIT_2x1,      // Half-block (even better compatibility)
        NCBLIT_1x1,      // ASCII (maximum compatibility)
    };

    struct ncplane* result = nullptr;

    for (ncblitter_e blitter : fallback_chain) {
        // Skip duplicates in fallback chain
        if (result == nullptr || blitter != preferred_blitter) {
            vopts->blitter = blitter;
            result = ncvisual_blit(nc, visual, vopts);

            if (result != nullptr) {
                if (blitter != preferred_blitter) {
                    spdlog::info("Fell back to {} blitter", BlitterName(blitter));
                } else {
                    spdlog::debug("Using {} blitter", BlitterName(blitter));
                }
                return result;
            } else {
                spdlog::debug("Failed to blit with {} blitter, trying fallback", BlitterName(blitter));
            }
        }
    }

    spdlog::error("Failed to blit album art with any blitter");
    return nullptr;
}

volatile sig_atomic_t signal_received = 0;
struct notcurses* nc = nullptr;
Theme theme; // what everything is drawn in, chosen once notcurses has started

void SignalHandler(int signum)
{
    signal_received = signum;
}

void Cleanup()
{
    if (nc)
    {
        // Clear the screen before stopping
        struct ncplane* stdplane = notcurses_stdplane(nc);
        ncplane_erase(stdplane);
        notcurses_render(nc);

        notcurses_stop(nc);
        nc = nullptr;

        // Additional terminal cleanup. Only after the UI ran: clearing the screen on
        // an early exit would wipe the error message explaining it.
        std::cout << "\033[2J\033[H" << std::flush;  // Clear screen and move cursor to home
    }
}

// Shortens text to at most max_columns terminal columns, ending with "..."
// when something was cut. Takes a signed width so that a negative one (a
// terminal narrower than the label in front of the text) gives "".
std::string TruncateString(const std::string &str, int max_columns)
{
    return max_columns > 0 ? FitToColumns(str, static_cast<size_t>(max_columns)) : std::string();
}

// The column that centers text in a row `cols` wide, or 0 if it is wider
int CenteredColumn(unsigned int cols, const std::string &text)
{
    return std::max(0, (static_cast<int>(cols) - static_cast<int>(DisplayWidth(text))) / 2);
}

std::filesystem::path LogPath()
{
    const char *home_env = std::getenv("HOME");
    std::string home = home_env ? home_env : ".";
    return std::filesystem::path(home) / ".cache" / "tui-player" / "tui-player.log";
}

void InitializeLogger(bool verbose)
{
    const std::filesystem::path log_path = LogPath();

    try
    {
        // Create log directory if it doesn't exist
        std::filesystem::create_directories(log_path.parent_path());

        // Create file logger
        auto logger = spdlog::basic_logger_mt("tui-player", log_path.string());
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

        spdlog::info("TUI Player started");
        spdlog::info("Log file: {}", log_path.string());
    }
    catch (const std::exception &e)
    {
        std::cerr << "Warning: Failed to initialize logger: " << e.what() << std::endl;
    }
}

// Loads the album art embedded in an audio file; nullptr if there is none or it
// can't be loaded. The caller owns the result (ncvisual_destroy).
struct ncvisual *LoadAlbumArt(const std::string &filepath)
{
    namespace fs = std::filesystem;
    std::string ext = fs::path(filepath).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

    std::vector<unsigned char> image_data;
    std::string mime_type;

    // FLAC and Ogg files share a picture format
    auto use_first_picture = [&](const TagLib::List<TagLib::FLAC::Picture *> &pictures)
    {
        if (!pictures.isEmpty())
        {
            const auto *picture = pictures.front();
            const auto data = picture->data();
            image_data.assign(data.data(), data.data() + data.size());
            mime_type = picture->mimeType().to8Bit();
        }
    };

    // Try MP3/ID3v2
    if (ext == ".mp3")
    {
        TagLib::MPEG::File file(filepath.c_str());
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
                    mime_type = frame->mimeType().to8Bit();
                }
            }
        }
    }
    // Try FLAC
    else if (ext == ".flac")
    {
        TagLib::FLAC::File file(filepath.c_str());
        if (file.isValid())
        {
            use_first_picture(file.pictureList());
        }
    }
    // Try Ogg Vorbis
    else if (ext == ".ogg")
    {
        TagLib::Ogg::Vorbis::File file(filepath.c_str());
        if (file.isValid() && file.tag())
        {
            use_first_picture(file.tag()->pictureList());
        }
    }
    // Try MP4/M4A
    else if (ext == ".m4a" || ext == ".mp4")
    {
        TagLib::MP4::File file(filepath.c_str());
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

                    // Determine extension from format
                    switch (cover.format())
                    {
                        case TagLib::MP4::CoverArt::JPEG:
                            mime_type = "image/jpeg";
                            break;
                        case TagLib::MP4::CoverArt::PNG:
                            mime_type = "image/png";
                            break;
                        default:
                            mime_type = "image/jpeg";
                            break;
                    }
                }
            }
        }
    }

    // No album art
    if (image_data.empty())
    {
        return nullptr;
    }

    // Determine file extension from MIME type
    std::string file_ext = ".jpg";
    if (mime_type == "image/png")
    {
        file_ext = ".png";
    }

    // Notcurses only loads images from files, so write the image to a temporary
    // file with a unique name (so several tui-player instances can't overwrite
    // each other's), load it, and delete it again straight away
    const char *home_env = std::getenv("HOME");
    std::string home = home_env ? home_env : ".";
    fs::path temp_dir = fs::path(home) / ".cache" / "tui-player";
    std::error_code ec;
    fs::create_directories(temp_dir, ec);

    std::string temp_path = (temp_dir / ("album_art_XXXXXX" + file_ext)).string();
    int fd = mkstemps(temp_path.data(), static_cast<int>(file_ext.size()));
    if (fd < 0)
    {
        spdlog::error("Failed to create album art file in {}: {}", temp_dir.string(), std::strerror(errno));
        return nullptr;
    }

    bool written = true;
    const unsigned char *data = image_data.data();
    size_t remaining = image_data.size();
    while (remaining > 0)
    {
        ssize_t n = ::write(fd, data, remaining);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
        {
            written = false;
            break;
        }
        data += n;
        remaining -= static_cast<size_t>(n);
    }
    ::close(fd);

    struct ncvisual *visual = nullptr;
    if (!written)
    {
        spdlog::error("Failed to write album art to {}: {}", temp_path, std::strerror(errno));
    }
    else
    {
        visual = ncvisual_from_file(temp_path.c_str());
        if (!visual)
        {
            spdlog::warn("Failed to load album art for {}", SafeText(filepath));
        }
    }

    fs::remove(temp_path, ec);
    return visual;
}

// Removes the shared album_art.jpg/.png that older versions left in the cache
void RemoveLegacyAlbumArtFiles()
{
    namespace fs = std::filesystem;
    const char *home_env = std::getenv("HOME");
    std::string home = home_env ? home_env : ".";
    std::error_code ec;
    for (const char *name : {"album_art.jpg", "album_art.png"})
    {
        fs::remove(fs::path(home) / ".cache" / "tui-player" / name, ec);
    }
}

// The volume, the track number, and shuffle and repeat when they are on. Shorter
// where the terminal is too narrow.
static std::string StatusInfo(int volume_percent, const Playlist &playlist, RepeatMode repeat, unsigned int columns)
{
    const std::string track = std::to_string(playlist.currentIndex() + 1);
    const std::string count = std::to_string(playlist.size());
    const std::string volume = std::to_string(volume_percent) + "%";

    std::string info = "Volume: " + std::string(4 - std::min<size_t>(4, volume.size()), ' ') + volume;
    std::string brief = "Vol " + volume;
    if (playlist.size() > 1)
    {
        info += "  |  Track " + track + " of " + count;
        brief += "  " + track + "/" + count;
    }
    if (playlist.shuffled())
    {
        info += "  |  Shuffle";
        brief += "  Shuf";
    }
    if (repeat != RepeatMode::Off)
    {
        const std::string which = repeat == RepeatMode::One ? "one" : "all";
        info += "  |  Repeat " + which;
        brief += "  Rep " + which;
    }
    return info.size() <= columns ? info : brief;
}

// The background of the screen: the theme's, or else the terminal's own
static uint64_t ScreenChannels()
{
    uint64_t channels = 0;
    if (theme.background)
    {
        ncchannels_set_bg_rgb(&channels, *theme.background);
    }
    return channels;
}

// Has the text that is written next on a plane use the screen's background
static void UseScreenBackground(struct ncplane *plane)
{
    if (theme.background)
    {
        ncplane_set_bg_rgb(plane, *theme.background);
    }
    else
    {
        ncplane_set_bg_default(plane);
    }
}

// The colors the terminal uses, as far as it told notcurses
static TerminalColors ReadTerminalColors(struct notcurses *context)
{
    TerminalColors colors;
    uint32_t color = 0;
    if (notcurses_default_foreground(context, &color) == 0)
    {
        colors.foreground = color;
    }
    if (notcurses_default_background(context, &color) == 0)
    {
        colors.background = color;
    }
    if (ncpalette *palette = ncpalette_new(context))
    {
        std::array<Color, 16> basic = {};
        for (size_t i = 0; i < basic.size(); ++i)
        {
            ncpalette_get(palette, static_cast<int>(i), &basic[i]);
        }
        ncpalette_free(palette);
        // All black if the terminal didn't say
        if (std::any_of(basic.begin(), basic.end(), [](Color c) { return c != 0; }))
        {
            colors.palette = basic;
        }
    }
    return colors;
}

// The row of the status plane with the progress bar
constexpr int kProgressRow = 5;

// Update only the dynamic status information (time, progress, volume, state)
void DrawStatusUpdate(struct ncplane* status_plane, AudioPlayer &player, const Playlist &playlist, RepeatMode repeat)
{
    // If status_plane is null (terminal too small), skip drawing
    if (!status_plane)
    {
        return;
    }

    // Get dimensions for centering
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(status_plane, &rows, &cols);
    unsigned int term_cols = 0;
    ncplane_dim_yx(ncplane_parent(status_plane), nullptr, &term_cols);

    UseScreenBackground(status_plane);

    // Get player state
    int pos = player.getPosition();
    int dur = player.getDuration();
    float vol = player.getVolume();

    // State indicator with sophisticated colors
    std::string state;
    Color state_color = 0;
    if (player.isPlaying())
    {
        state = "▶ Playing";
        state_color = theme.playing;
    }
    else if (player.isPaused())
    {
        state = "⏸ Paused";
        state_color = theme.paused;
    }
    else
    {
        state = "⏹ Stopped";
        state_color = theme.stopped;
    }

    // Clear only lines 4-6 (state, progress, volume - the dynamic parts)
    ncplane_putstr_yx(status_plane, 4, 0, std::string(term_cols, ' ').c_str());
    ncplane_putstr_yx(status_plane, kProgressRow, 0, std::string(term_cols, ' ').c_str());
    ncplane_putstr_yx(status_plane, 6, 0, std::string(term_cols, ' ').c_str());

    // Line 4: State and time
    char time_buf[32];
    snprintf(time_buf, sizeof(time_buf), "  %02d:%02d / %02d:%02d",
             pos / 60000, (pos / 1000) % 60,
             (dur / 1000) / 60, (dur / 1000) % 60);
    std::string state_line = state + time_buf;
    int state_x = CenteredColumn(term_cols, state_line);

    ncplane_set_fg_rgb(status_plane, state_color);
    ncplane_set_styles(status_plane, NCSTYLE_BOLD);
    ncplane_putstr_yx(status_plane, 4, state_x, state.c_str());
    ncplane_set_styles(status_plane, NCSTYLE_NONE);
    ncplane_set_fg_rgb(status_plane, theme.progress);
    ncplane_putstr(status_plane, time_buf);

    // Progress bar
    const ProgressBar bar = ProgressBarPlace(static_cast<int>(term_cols));
    const int progress_width = bar.width;
    if (progress_width > 0)
    {
        float progress = dur > 0 ? static_cast<float>(pos) / dur : 0.0f;
        int filled = static_cast<int>(progress * (progress_width - 2));

        ncplane_set_fg_rgb(status_plane, theme.progress);
        ncplane_putstr_yx(status_plane, kProgressRow, bar.column, "[");
        for (int i = 0; i < progress_width - 2; ++i)
        {
            if (i < filled)
            {
                ncplane_set_fg_rgb(status_plane, theme.progress);
                ncplane_putstr(status_plane, "━");
            }
            else if (i == filled)
            {
                ncplane_set_fg_rgb(status_plane, theme.playing);
                ncplane_putstr(status_plane, "▶");
            }
            else
            {
                ncplane_set_fg_rgb(status_plane, theme.track);
                ncplane_putstr(status_plane, "─");
            }
        }
        ncplane_set_fg_rgb(status_plane, theme.progress);
        ncplane_putstr(status_plane, "]");
    }

    // Line 6: Volume and track info - centered
    const std::string info = StatusInfo(static_cast<int>(std::lround(vol * 100)), playlist, repeat, term_cols);
    const int info_x = CenteredColumn(term_cols, info);
    ncplane_set_fg_rgb(status_plane, theme.violet);
    ncplane_putstr_yx(status_plane, 6, info_x, info.c_str());
}

// Keyboard controls shown in the help overlay. Keep in sync with HandleCommand().
// No more than 13 entries, and 15 characters for the action, fit in the smallest
// terminal.
struct HelpEntry
{
    const char *keys;
    const char *action;
};

static const HelpEntry HELP_ENTRIES[] = {
    {"Space", "Play / pause"},
    {"u / s", "Pause / stop"},
    {"n / p", "Next / previous"},
    {"f / Right", "Forward 10s"},
    {"b / Left", "Back 10s"},
    {"+ / -", "Volume (Up/Dn)"},
    {"z / r", "Shuffle/repeat"},
    {"l, /", "Playlist/search"},
    {"i / t", "Song info / log"},
    {"y / v", "Lyrics / layout"},
    {"e", "Spectrum"},
    {"j/k/Enter", "Select and play"},
    {"h / q", "Close help/quit"},
};

// Creates the pop-up plane: a box centered on the screen, with a border and a
// title, on top of the album art and status. nullptr if that fails.
static struct ncplane *CreatePopup(UIPlanes &planes, int box_rows, int box_cols, const std::string &title)
{
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(planes.stdplane, &rows, &cols);

    // Center in the area between the title row and the status block (the bottom 8
    // rows) when it fits there; otherwise center on the whole screen
    struct ncplane_options opts = {};
    const int area_top = 1;
    const int area_rows = static_cast<int>(rows) - 8 - area_top;
    if (box_rows <= area_rows)
    {
        opts.y = area_top + (area_rows - box_rows) / 2;
    }
    else
    {
        opts.y = (static_cast<int>(rows) - box_rows) / 2;
    }
    opts.x = (static_cast<int>(cols) - box_cols) / 2;
    opts.rows = box_rows;
    opts.cols = box_cols;
    planes.popup_plane = ncplane_create(planes.stdplane, &opts);
    if (!planes.popup_plane)
    {
        spdlog::error("Failed to create pop-up plane");
        return nullptr;
    }
    struct ncplane *n = planes.popup_plane;

    // Opaque dark background so the art and status underneath don't show through
    uint64_t base = 0;
    ncchannels_set_fg_rgb(&base, theme.text);
    ncchannels_set_bg_rgb(&base, theme.popup);
    ncplane_set_base(n, " ", 0, base);
    ncplane_set_bg_rgb(n, theme.popup);

    // Border, with the title on the top edge
    uint64_t border_channels = 0;
    ncchannels_set_fg_rgb(&border_channels, theme.accent);
    ncchannels_set_bg_rgb(&border_channels, theme.popup);
    ncplane_perimeter_rounded(n, 0, border_channels, 0);
    if (static_cast<int>(title.size()) + 4 <= box_cols)
    {
        ncplane_set_fg_rgb(n, theme.strong);
        ncplane_set_styles(n, NCSTYLE_BOLD);
        ncplane_putstr_yx(n, 0, (box_cols - static_cast<int>(title.size())) / 2, title.c_str());
        ncplane_set_styles(n, NCSTYLE_NONE);
    }
    ncplane_move_top(n);
    return n;
}

// Removes the pop-up, if there is one
static void ClosePopup(UIPlanes &planes)
{
    if (planes.popup_plane)
    {
        ncplane_destroy(planes.popup_plane);
        planes.popup_plane = nullptr;
    }
}

// Draws the bars of the spectrum, as wide as the progress bar below them
static void DrawSpectrum(struct ncplane *plane, Spectrum &spectrum, const AudioPlayer &player, double seconds)
{
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(plane, &rows, &cols);
    const ProgressBar place = ProgressBarPlace(static_cast<int>(cols));
    constexpr int kBarWidth = 2, kGap = 1;
    const int bar_count = std::max(1, (place.width + kGap) / (kBarWidth + kGap));
    const int left = (static_cast<int>(cols) - (bar_count * (kBarWidth + kGap) - kGap)) / 2;

    // While nothing plays, the last samples stay the same: let the bars fall
    std::array<float, Spectrum::kWindow> samples{};
    const bool playing = player.isPlaying();
    if (playing)
    {
        player.latestSamples(samples);
    }
    const std::vector<float> &bars = spectrum.update(playing ? std::span<const float>(samples) : std::span<const float>(),
                                                     player.sampleRate(), static_cast<size_t>(bar_count), seconds);

    ncplane_erase(plane);
    UseScreenBackground(plane);
    ncplane_set_fg_rgb(plane, theme.progress);
    for (int row = 0; row < static_cast<int>(rows); ++row)
    {
        for (int bar = 0; bar < bar_count; ++bar)
        {
            const char *cell = BarCell(bars[static_cast<size_t>(bar)], static_cast<int>(rows) - 1 - row, static_cast<int>(rows));
            for (int x = 0; x < kBarWidth; ++x)
            {
                ncplane_putstr_yx(plane, row, left + bar * (kBarWidth + kGap) + x, cell);
            }
        }
    }
}

// Draws the help overlay: a bordered box centered on the screen, on top of the
// album art and status. Uses two columns when the terminal is wide enough and
// one column otherwise. Destroys any previous overlay; pass show=false to remove it.
void DrawHelpOverlay(UIPlanes &planes, bool show)
{
    ClosePopup(planes);
    if (!show)
    {
        return;
    }

    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(planes.stdplane, &rows, &cols);

    const int entry_count = static_cast<int>(sizeof(HELP_ENTRIES) / sizeof(HELP_ENTRIES[0]));
    int key_width = 0, action_width = 0;
    for (const auto &e : HELP_ENTRIES)
    {
        key_width = std::max(key_width, static_cast<int>(strlen(e.keys)));
        action_width = std::max(action_width, static_cast<int>(strlen(e.action)));
    }
    const int entry_width = key_width + 2 + action_width; // key, gap, action
    const int column_gap = 4;
    int pad_x = 2;            // space between border and text
    const int border = 1;

    // Two columns if they fit, else one; at the minimum terminal width, narrow the padding
    int columns = 2;
    int box_cols = 2 * border + 2 * pad_x + 2 * entry_width + column_gap;
    if (box_cols > static_cast<int>(cols))
    {
        columns = 1;
        box_cols = 2 * border + 2 * pad_x + entry_width;
        if (box_cols > static_cast<int>(cols))
        {
            pad_x = 1;
            box_cols = 2 * border + 2 * pad_x + entry_width;
        }
    }
    const int entry_rows = (entry_count + columns - 1) / columns;
    int pad_y = 1; // blank row above and below the entries, dropped if the terminal is too short
    int box_rows = 2 * border + 2 * pad_y + entry_rows;
    if (box_rows > static_cast<int>(rows))
    {
        pad_y = 0;
        box_rows = 2 * border + entry_rows;
    }

    // Shrink to the terminal if needed (only below the 30x15 minimum); rows that don't fit are skipped
    box_cols = std::min(box_cols, static_cast<int>(cols));
    box_rows = std::min(box_rows, static_cast<int>(rows));
    if (box_cols < 10 || box_rows < 4)
    {
        return;
    }

    struct ncplane *n = CreatePopup(planes, box_rows, box_cols, " Keyboard Controls ");
    if (!n)
    {
        return;
    }

    // Entries fill the first column top to bottom, then the second
    const int top = border + pad_y;
    const int left = border + pad_x;
    const int max_row = box_rows - border - pad_y; // exclusive: keep the bottom border and padding clear
    for (int i = 0; i < entry_count; ++i)
    {
        int col = i / entry_rows;
        int row = top + i % entry_rows;
        if (row >= max_row)
        {
            continue;
        }
        int x = left + col * (entry_width + column_gap);

        ncplane_set_fg_rgb(n, theme.key);
        ncplane_set_styles(n, NCSTYLE_BOLD);
        ncplane_putstr_yx(n, row, x, HELP_ENTRIES[i].keys);
        ncplane_set_styles(n, NCSTYLE_NONE);

        ncplane_set_fg_rgb(n, theme.text);
        ncplane_putstr_yx(n, row, x + key_width + 2, HELP_ENTRIES[i].action);
    }
}

// Draws the song info over the album art, with long values on several lines so
// that file names are shown in full
static void DrawInfoPopup(UIPlanes &planes, const std::vector<InfoEntry> &info)
{
    ClosePopup(planes);

    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(planes.stdplane, &rows, &cols);

    int label_width = 0, value_width = 0;
    for (const auto &entry : info)
    {
        label_width = std::max(label_width, static_cast<int>(DisplayWidth(entry.label)));
        value_width = std::max(value_width, static_cast<int>(DisplayWidth(entry.value)));
    }
    constexpr int kGap = 2;       // between labels and values
    constexpr int kMaxCols = 90;  // widest the box gets
    const int pad_x = cols >= 60 ? 2 : 1;
    const int around = 2 + 2 * pad_x + label_width + kGap; // everything but the values
    value_width = std::clamp(std::min(static_cast<int>(cols), kMaxCols) - around, 1, std::max(1, value_width));

    struct Row
    {
        std::string label;
        std::string value;
    };
    std::vector<Row> lines;
    for (const auto &entry : info)
    {
        std::string label = entry.label;
        for (const auto &part : WrapWhole(entry.value, value_width))
        {
            lines.push_back({label, part});
            label.clear();
        }
    }

    // Leave out the blank rows if they don't fit, then the last lines
    const int line_count = static_cast<int>(lines.size());
    const int pad_y = line_count + 4 <= static_cast<int>(rows) ? 1 : 0;
    const int shown = std::min(line_count, static_cast<int>(rows) - 2);
    struct ncplane *n = CreatePopup(planes, shown + 2 + 2 * pad_y, around + value_width, " Song Info ");
    if (!n)
    {
        return;
    }

    for (int i = 0; i < shown; ++i)
    {
        const int y = 1 + pad_y + i;
        ncplane_set_fg_rgb(n, theme.key);
        ncplane_set_styles(n, NCSTYLE_BOLD);
        ncplane_putstr_yx(n, y, 1 + pad_x, lines[i].label.c_str());
        ncplane_set_styles(n, NCSTYLE_NONE);
        ncplane_set_fg_rgb(n, theme.text);
        const bool cut_off = i == shown - 1 && shown < line_count;
        ncplane_putstr_yx(n, y, 1 + pad_x + label_width + kGap, cut_off ? "…" : lines[i].value.c_str());
    }
}

// Draws the end of the log over the whole screen, newest line at the bottom.
// Logs nothing itself, as that would change the log it shows.
static void DrawLogView(UIPlanes &planes, const LogTail &log)
{
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(planes.stdplane, &rows, &cols);
    if (!planes.log_plane)
    {
        struct ncplane_options opts = {};
        opts.rows = rows;
        opts.cols = cols;
        planes.log_plane = ncplane_create(planes.stdplane, &opts);
        if (!planes.log_plane)
        {
            return;
        }
    }
    struct ncplane *n = planes.log_plane;
    ncplane_move_top(n);
    ncplane_set_base(n, " ", 0, ScreenChannels()); // Opaque: nothing underneath shows through
    ncplane_erase(n);
    UseScreenBackground(n);

    uint64_t border_channels = ScreenChannels();
    ncchannels_set_fg_rgb(&border_channels, theme.accent);
    ncplane_perimeter_rounded(n, 0, border_channels, 0);

    const int text_width = static_cast<int>(cols) - 4; // inside the border and a space each side
    const auto put_centered = [&](int y, const std::string &text)
    {
        const std::string fitted = FitToColumns(" " + text + " ", text_width);
        ncplane_putstr_yx(n, y, CenteredColumn(cols, fitted), fitted.c_str());
    };
    ncplane_set_fg_rgb(n, theme.strong);
    ncplane_set_styles(n, NCSTYLE_BOLD);
    const std::string path = SafeText(log.path().string());
    const bool path_fits = static_cast<int>(DisplayWidth(path)) + 2 <= text_width;
    put_centered(0, path_fits ? path : log.path().filename().string());
    ncplane_set_styles(n, NCSTYLE_NONE);
    ncplane_set_fg_rgb(n, theme.muted);
    put_centered(static_cast<int>(rows) - 1,
                 spdlog::should_log(spdlog::level::info) ? "t: close"
                                                         : "t: close | only problems are logged without --verbose");

    if (log.lines().empty())
    {
        put_centered(static_cast<int>(rows) / 2, "The log is empty");
        return;
    }

    // Fill the screen from the bottom up, long lines on several rows
    int y = static_cast<int>(rows) - 2;
    for (auto line = log.lines().rbegin(); line != log.lines().rend() && y >= 1; ++line)
    {
        switch (line->level)
        {
        case LogLevel::Error:
            ncplane_set_fg_rgb(n, theme.stopped);
            break;
        case LogLevel::Warning:
            ncplane_set_fg_rgb(n, theme.paused);
            break;
        case LogLevel::Info:
            ncplane_set_fg_rgb(n, theme.text);
            break;
        case LogLevel::Debug:
            ncplane_set_fg_rgb(n, theme.muted);
            break;
        }
        const auto parts = WrapWhole(line->text, text_width);
        for (auto part = parts.rbegin(); part != parts.rend() && y >= 1; ++part, --y)
        {
            ncplane_putstr_yx(n, y, 2, part->c_str());
        }
    }
}

// info is the song info to pop up, or nullptr
void DrawUI(UIPlanes& planes, AudioPlayer &player, const Playlist &playlist, RepeatMode repeat, bool show_help,
            const std::vector<InfoEntry> *info, ncblitter_e blitter)
{
    // If planes are null (terminal too small), skip drawing
    if (!planes.status_plane || !planes.art_plane)
    {
        return;
    }

    // Clear planes
    ncplane_erase(planes.stdplane);
    ncplane_erase(planes.status_plane);
    ncplane_erase(planes.art_plane);
    UseScreenBackground(planes.stdplane);
    UseScreenBackground(planes.status_plane);

    // Get dimensions
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(planes.stdplane, &rows, &cols);

    // Draw title bar
    ncplane_set_fg_rgb(planes.stdplane, theme.accent);
    ncplane_set_styles(planes.stdplane, NCSTYLE_BOLD);
    std::string title = " TUI Player ";
    ncplane_putstr_yx(planes.stdplane, 0, (cols - title.length()) / 2, title.c_str());
    ncplane_set_styles(planes.stdplane, NCSTYLE_NONE);

    // Draw album art if available
    if (planes.album_art_visual)
    {
        struct ncvisual_options vopts = {};
        vopts.n = planes.art_plane;
        vopts.scaling = NCSCALE_SCALE;
        vopts.flags = 0;

        // Render the visual with fallback support
        struct ncplane* result = BlitWithFallback(nc, planes.album_art_visual, &vopts, blitter);
        if (result == nullptr)
        {
            spdlog::warn("Failed to blit album art visual with any blitter");
        }
    }

    const TrackMetadata &track = playlist.current();

    // Calculate max width for centering (use 80% of terminal width or less)
    int max_status_width = std::min(static_cast<int>(cols * 0.8), 80);

    // Line 0: Song title
    std::string song_label = "Song: ";
    std::string song_value;
    if (track.title)
    {
        song_value = TruncateString(*track.title, max_status_width - static_cast<int>(song_label.length()));
    }
    else
    {
        song_value = TruncateString(track.filename, max_status_width - static_cast<int>(song_label.length()));
    }
    std::string song_line = song_label + song_value;
    int song_x = CenteredColumn(cols, song_line);

    ncplane_set_fg_rgb(planes.status_plane, theme.strong);
    ncplane_putstr_yx(planes.status_plane, 0, song_x, song_label.c_str());
    ncplane_set_styles(planes.status_plane, NCSTYLE_BOLD);
    ncplane_putstr(planes.status_plane, song_value.c_str());
    ncplane_set_styles(planes.status_plane, NCSTYLE_NONE);

    // Line 1: Artist
    std::string artist_label = "Artist: ";
    std::string artist_value;
    if (track.artist)
    {
        artist_value = TruncateString(*track.artist, max_status_width - static_cast<int>(artist_label.length()));
    }
    else
    {
        artist_value = "Unknown";
    }
    std::string artist_line = artist_label + artist_value;
    int artist_x = CenteredColumn(cols, artist_line);

    ncplane_set_fg_rgb(planes.status_plane, theme.key);
    ncplane_putstr_yx(planes.status_plane, 1, artist_x, artist_label.c_str());
    ncplane_set_styles(planes.status_plane, NCSTYLE_BOLD);
    if (track.artist)
    {
        ncplane_putstr(planes.status_plane, artist_value.c_str());
    }
    else
    {
        ncplane_set_fg_rgb(planes.status_plane, theme.muted);
        ncplane_putstr(planes.status_plane, artist_value.c_str());
    }
    ncplane_set_styles(planes.status_plane, NCSTYLE_NONE);

    // Line 2: Album
    std::string album_label = "Album: ";
    std::string album_value;
    if (track.album)
    {
        album_value = TruncateString(*track.album, max_status_width - static_cast<int>(album_label.length()));
    }
    else
    {
        album_value = "Unknown";
    }
    std::string album_line = album_label + album_value;
    int album_x = CenteredColumn(cols, album_line);

    ncplane_set_fg_rgb(planes.status_plane, theme.violet);
    ncplane_putstr_yx(planes.status_plane, 2, album_x, album_label.c_str());
    ncplane_set_styles(planes.status_plane, NCSTYLE_BOLD);
    if (track.album)
    {
        ncplane_putstr(planes.status_plane, album_value.c_str());
    }
    else
    {
        ncplane_set_fg_rgb(planes.status_plane, theme.muted);
        ncplane_putstr(planes.status_plane, album_value.c_str());
    }
    ncplane_set_styles(planes.status_plane, NCSTYLE_NONE);

    // Line 3: Empty line for spacing

    // Lines 4-6: Dynamic status (state, progress, volume) - drawn by DrawStatusUpdate
    DrawStatusUpdate(planes.status_plane, player, playlist, repeat);

    // Hint on the bottom row, below the status block
    if (!show_help)
    {
        const std::string hint = "Press 'h' for help, 'q' to quit";
        if (cols >= hint.size())
        {
            ncplane_set_fg_rgb(planes.stdplane, theme.muted);
            ncplane_putstr_yx(planes.stdplane, rows - 1, (cols - hint.size()) / 2, hint.c_str());
        }
    }

    DrawHelpOverlay(planes, show_help);
    if (info)
    {
        DrawInfoPopup(planes, *info);
    }
}

// The line the user types a search in, on the bottom border of the playlist
static void DrawSearchLine(struct ncplane *plane, const PlaylistSearch &search, size_t cursor)
{
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(plane, &rows, &cols);

    const std::vector<size_t> &matches = search.matches();
    std::string found;
    if (const auto match = std::ranges::find(matches, cursor); match != matches.end())
    {
        found = std::to_string(match - matches.begin() + 1) + " of " + std::to_string(matches.size()) +
                (matches.size() > 1 ? " (↑/↓) " : " ");
    }
    else if (!matches.empty())
    {
        found = std::to_string(matches.size()) + " found (↑/↓) ";
    }
    else if (!search.query().empty())
    {
        found = "no match ";
    }

    // In a narrow terminal, leave room for the query rather than for the rest
    const std::string label = cols >= 40 ? " Search: " : " /";
    const auto room_beside = [&](const std::string &text)
    { return static_cast<int>(cols) - 4 - static_cast<int>(DisplayWidth(label) + DisplayWidth(text)) - 2; };
    if (room_beside(found) < 10)
    {
        found.clear();
    }
    const int room = room_beside(found);

    // Show the end of a query that is too long
    std::string query = search.query();
    while (!query.empty() && static_cast<int>(DisplayWidth(query)) > room)
    {
        do
        {
            query.erase(0, 1);
        } while (!query.empty() && (static_cast<unsigned char>(query[0]) & 0xC0) == 0x80);
    }

    const int row = static_cast<int>(rows) - 1;
    ncplane_set_fg_rgb(plane, theme.key);
    ncplane_putstr_yx(plane, row, 2, label.c_str());
    ncplane_set_fg_rgb(plane, theme.strong);
    ncplane_set_styles(plane, NCSTYLE_BOLD);
    ncplane_putstr(plane, (query + "▏").c_str());
    ncplane_set_styles(plane, NCSTYLE_NONE);
    ncplane_set_fg_rgb(plane, theme.muted);
    ncplane_putstr(plane, (" " + found).c_str());
}

void DrawPlaylistView(struct ncplane* playlist_plane,
                      const Playlist& playlist,
                      size_t cursor_position,
                      size_t scroll_offset,
                      const PlaylistSearch *search)
{
    if (!playlist_plane)
    {
        return;
    }

    // Clear the plane. Its empty cells are spaces, so the album art doesn't show
    // through them.
    ncplane_set_base(playlist_plane, " ", 0, ScreenChannels());
    ncplane_erase(playlist_plane);
    UseScreenBackground(playlist_plane);

    // Get dimensions
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(playlist_plane, &rows, &cols);

    // Draw border and title
    ncplane_set_fg_rgb(playlist_plane, theme.progress);
    ncplane_set_styles(playlist_plane, NCSTYLE_BOLD);

    // Top border - build as string
    std::string top_border;
    top_border += "┌";
    for (unsigned int i = 1; i < cols - 1; ++i)
    {
        top_border += "─";
    }
    top_border += "┐";
    ncplane_putstr_yx(playlist_plane, 0, 0, top_border.c_str());

    // Title
    std::string title = " Playlist ";
    int title_x = (cols - title.length()) / 2;
    ncplane_putstr_yx(playlist_plane, 0, title_x, title.c_str());

    // Side borders
    for (unsigned int i = 1; i < rows - 1; ++i)
    {
        ncplane_putstr_yx(playlist_plane, i, 0, "│");
        ncplane_putstr_yx(playlist_plane, i, cols - 1, "│");
    }

    // Bottom border - build as string
    std::string bottom_border;
    bottom_border += "└";
    for (unsigned int i = 1; i < cols - 1; ++i)
    {
        bottom_border += "─";
    }
    bottom_border += "┘";
    ncplane_putstr_yx(playlist_plane, rows - 1, 0, bottom_border.c_str());

    ncplane_set_styles(playlist_plane, NCSTYLE_NONE);

    // Calculate available space for tracks
    int content_height = rows - 2;  // Subtract top and bottom borders
    int content_width = cols - 5;   // "│ ▶ " before the text, "│" after it

    // Get playlist tracks
    const auto& tracks = playlist.tracks();
    size_t current_playing_index = playlist.currentIndex();

    // Draw tracks
    int display_row = 1;  // Start below top border
    for (size_t i = scroll_offset; i < tracks.size() && display_row < static_cast<int>(rows - 1); ++i)
    {
        const auto& track = tracks[i];

        // Format: "Artist - Title" or fallback to filename
        std::string display_text;
        if (track.artist && track.title)
        {
            display_text = *track.artist + " - " + *track.title;
        }
        else if (track.title)
        {
            display_text = *track.title;
        }
        else
        {
            display_text = track.filename;
        }

        display_text = TruncateString(display_text, content_width);

        // Determine styling
        bool is_cursor = (i == cursor_position);
        bool is_playing = (i == current_playing_index);

        // Apply styling
        if (is_cursor && is_playing)
        {
            // Both cursor and playing - bright highlight
            ncplane_set_bg_rgb(playlist_plane, theme.strong);
            ncplane_set_fg_rgb(playlist_plane, theme.popup);
            ncplane_set_styles(playlist_plane, NCSTYLE_BOLD);
            ncplane_putstr_yx(playlist_plane, display_row, 2, "▶ ");
            ncplane_putstr(playlist_plane, display_text.c_str());
        }
        else if (is_cursor)
        {
            // Just cursor - selection highlight
            ncplane_set_bg_rgb(playlist_plane, theme.selection);
            ncplane_set_fg_rgb(playlist_plane, theme.strong);
            ncplane_set_styles(playlist_plane, NCSTYLE_NONE);
            ncplane_putstr_yx(playlist_plane, display_row, 2, "  ");
            ncplane_putstr(playlist_plane, display_text.c_str());
        }
        else if (is_playing)
        {
            // Just playing - marker only
            ncplane_set_fg_rgb(playlist_plane, theme.playing);
            ncplane_set_styles(playlist_plane, NCSTYLE_BOLD);
            ncplane_putstr_yx(playlist_plane, display_row, 2, "▶ ");
            ncplane_putstr(playlist_plane, display_text.c_str());
        }
        else
        {
            // Regular track
            ncplane_set_fg_rgb(playlist_plane, theme.text);
            ncplane_set_styles(playlist_plane, NCSTYLE_NONE);
            ncplane_putstr_yx(playlist_plane, display_row, 2, "  ");
            ncplane_putstr(playlist_plane, display_text.c_str());
        }

        // Reset background
        UseScreenBackground(playlist_plane);
        ncplane_set_styles(playlist_plane, NCSTYLE_NONE);

        display_row++;
    }

    // Draw scrollbar if needed
    if (tracks.size() > static_cast<size_t>(content_height))
    {
        int scrollbar_height = std::max(1, (content_height * content_height) / static_cast<int>(tracks.size()));
        int scrollbar_position = 1 + (scroll_offset * (content_height - scrollbar_height)) /
                                 std::max(1, static_cast<int>(tracks.size()) - content_height);

        ncplane_set_fg_rgb(playlist_plane, theme.track);
        for (int i = 1; i < static_cast<int>(rows - 1); ++i)
        {
            if (i >= scrollbar_position && i < scrollbar_position + scrollbar_height)
            {
                ncplane_putstr_yx(playlist_plane, i, cols - 2, "█");
            }
            else
            {
                ncplane_putstr_yx(playlist_plane, i, cols - 2, "░");
            }
        }
    }

    if (search)
    {
        DrawSearchLine(playlist_plane, *search, cursor_position);
        return;
    }

    // Draw footer with hints
    std::string footer = " j/k, PgUp/PgDn: navigate | Enter: play | l: close ";
    if (footer.length() + 2 > cols)
    {
        footer = " j/k: navigate | Enter: play | l: close ";
    }
    int footer_x = (cols - footer.length()) / 2;
    if (footer_x >= 0 && footer.length() <= cols - 2)
    {
        ncplane_set_fg_rgb(playlist_plane, theme.muted);
        ncplane_putstr_yx(playlist_plane, rows - 1, footer_x, footer.c_str());
    }
}

// The number of tracks that fit in the playlist view
static int PlaylistRows(const UIPlanes &planes)
{
    if (!planes.playlist_plane)
    {
        return 1;
    }
    unsigned int rows = 0;
    ncplane_dim_yx(planes.playlist_plane, &rows, nullptr);
    return std::max(1, static_cast<int>(rows) - 2); // without the borders
}

// Shortens a UTF-8 string to at most max_cols terminal columns, ending it with
// an ellipsis when something was cut.
static std::string FitToWidth(const std::string &s, int max_cols)
{
    if (max_cols <= 0)
        return "";
    int width = ncstrwidth(s.c_str(), nullptr, nullptr);
    if (width >= 0 && width <= max_cols)
        return s;

    // Keep whole code points while there is room for them plus the ellipsis
    std::string out;
    size_t i = 0;
    while (i < s.size())
    {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
        std::string next = out + s.substr(i, len);
        int w = ncstrwidth(next.c_str(), nullptr, nullptr);
        if (w < 0 || w > max_cols - 1)
            break;
        out = std::move(next);
        i += len;
    }
    return out + "…";
}

struct LyricsGeometry
{
    LyricsStyle style = LyricsStyle::Panel;
    int art_x = 0; // column of the album art
    int y = 0, x = 0, rows = 0, cols = 0; // the lyrics plane
};

static constexpr int kLyricsGap = 2;          // columns between art and panel
static constexpr int kLyricsMinBeside = 32;   // narrowest panel worth putting beside the art
static constexpr int kLyricsMaxPanel = 72;    // widest the panel gets
static constexpr int kLyricsOverlayLines = 7; // lines shown over the art: current ±3
static constexpr int kLyricsMinOverlay = 28;  // overlay may be wider than very narrow art

// Works out where the album art and the lyrics go for the given layout
// preference. Only meaningful when the art plane exists.
static LyricsGeometry ComputeLyricsGeometry(const UIPlanes &planes, bool show_lyrics,
                                            LyricsLayout layout)
{
    LyricsGeometry g;
    unsigned int screen_rows = 0, screen_cols = 0, art_rows = 0, art_cols = 0;
    int art_y = 0, art_x = 0;
    ncplane_dim_yx(planes.stdplane, &screen_rows, &screen_cols);
    ncplane_dim_yx(planes.art_plane, &art_rows, &art_cols);
    ncplane_yx(planes.art_plane, &art_y, &art_x);
    const int sc = static_cast<int>(screen_cols);
    const int ac = static_cast<int>(art_cols);

    g.art_x = std::max(0, (sc - ac) / 2); // centered when the lyrics are not beside it
    g.y = art_y;
    g.rows = static_cast<int>(art_rows);

    if (!planes.album_art_visual)
    {
        // Nothing to look at underneath: a centered panel
        g.style = LyricsStyle::Panel;
        g.cols = std::min(kLyricsMaxPanel, sc - 4);
        g.x = (sc - g.cols) / 2;
        return g;
    }

    const int room_beside = sc - 2 - ac - kLyricsGap; // one column margin each side
    if (show_lyrics && layout == LyricsLayout::Beside && room_beside >= kLyricsMinBeside)
    {
        g.style = LyricsStyle::Panel;
        g.cols = std::min(kLyricsMaxPanel, room_beside);
        const int total = ac + kLyricsGap + g.cols;
        g.art_x = (sc - total) / 2;
        g.x = g.art_x + ac + kLyricsGap;
        return g;
    }

    // Over the art, the same width as the art (long lines wrap), widened only
    // when the art is very narrow
    g.style = LyricsStyle::Overlay;
    g.cols = std::min(std::max(ac, kLyricsMinOverlay), sc - 2);
    g.x = std::clamp(g.art_x + (ac - g.cols) / 2, 0, sc - g.cols);
    return g;
}

// Rows available for lyric lines: inside the border for the panel, or the
// short window shown over the art.
static int LyricsContentRows(const LyricsGeometry &g)
{
    const int inside = std::max(0, g.rows - 2);
    return g.style == LyricsStyle::Overlay ? std::min(kLyricsOverlayLines, inside) : inside;
}

// Columns available for lyric text: inside the border and padding for the
// panel, or inside the box margins for the overlay
static int LyricsTextWidth(const LyricsGeometry &g)
{
    return std::max(0, g.cols - 4);
}

// Splits text into lines at most width columns wide, breaking at spaces. A
// word wider than width is cut short with an ellipsis.
static std::vector<std::string> WrapToWidth(const std::string &text, int width)
{
    std::vector<std::string> out;
    if (width <= 0)
        return out;
    std::istringstream words(text);
    std::string word, line;
    int line_width = 0;
    while (words >> word)
    {
        word = FitToWidth(word, width);
        const int w = std::max(0, ncstrwidth(word.c_str(), nullptr, nullptr));
        if (!line.empty() && line_width + 1 + w > width)
        {
            out.push_back(line);
            line.clear();
            line_width = 0;
        }
        if (!line.empty())
        {
            line += ' ';
            ++line_width;
        }
        line += word;
        line_width += w;
    }
    if (!line.empty() || out.empty())
        out.push_back(line);
    return out;
}

// One row of lyric text to draw, with how far its lyric line is from the
// current line (synced lyrics) so it can be faded; 0 for every unsynced line.
struct LyricRow
{
    int row;
    std::string text;
    int distance;
};

// The rows visible in content_rows rows starting at first_row, with each lyric
// line wrapped to width columns. For synced lyrics the current line sits in the
// middle, with earlier lines above it and later lines below.
static std::vector<LyricRow> VisibleLyricRows(const Lyrics &lyrics, int anchor, int first_row,
                                              int content_rows, int width)
{
    std::vector<LyricRow> out;
    const int count = static_cast<int>(lyrics.lines.size());
    const int last_row = first_row + content_rows - 1;
    auto wrapped = [&](int i)
    {
        // An empty synced line is an instrumental gap; in unsynced lyrics it
        // is just a break between verses
        const std::string &text = lyrics.lines[i].text;
        return WrapToWidth(text.empty() && lyrics.synced ? "♪" : text, width);
    };

    if (!lyrics.synced)
    {
        // anchor is the number of wrapped rows scrolled past (see LyricsAnchor)
        int skip = std::max(0, anchor);
        int row = first_row;
        for (int i = 0; i < count && row <= last_row; ++i)
            for (const std::string &piece : wrapped(i))
            {
                if (skip > 0)
                    --skip;
                else if (row <= last_row)
                    out.push_back({row++, piece, 0});
            }
        return out;
    }

    const int mid = first_row + (content_rows - 1) / 2;
    int above = mid - 1; // last free row above the current line
    int below = mid;     // first free row below it (the middle, before the first line)
    if (anchor >= 0 && anchor < count)
    {
        const auto pieces = wrapped(anchor);
        const int n = static_cast<int>(pieces.size());
        const int top = std::max(first_row, mid - (n - 1) / 2);
        for (int k = 0; k < n && top + k <= last_row; ++k)
            out.push_back({top + k, pieces[k], 0});
        above = top - 1;
        below = top + n;
    }
    for (int i = anchor - 1; i >= 0 && above >= first_row; --i)
    {
        const auto pieces = wrapped(i);
        for (int k = static_cast<int>(pieces.size()) - 1; k >= 0 && above >= first_row; --k)
            out.push_back({above--, pieces[k], anchor - i});
    }
    for (int i = std::max(0, anchor + 1); i < count && below <= last_row; ++i)
    {
        for (const std::string &piece : wrapped(i))
            if (below <= last_row)
                out.push_back({below++, piece, i - anchor});
    }
    return out;
}

// What the lyrics view is showing, so it is only redrawn when this changes:
// the current line for synced lyrics. Unsynced lyrics have no timings, so they
// scroll with the song's progress: the anchor is how many rows, after wrapping
// to width columns, have scrolled off the top, reaching the last row as the
// song ends.
static int LyricsAnchor(const std::optional<Lyrics> &lyrics, int64_t position_ms,
                        int64_t duration_ms, int content_rows, int width)
{
    if (!lyrics)
        return 0;
    if (lyrics->synced)
        return CurrentLyricLine(*lyrics, position_ms);
    if (duration_ms <= 0 || width <= 0)
        return 0;
    int64_t total_rows = 0;
    for (const LyricLine &line : lyrics->lines)
        total_rows += static_cast<int64_t>(WrapToWidth(line.text, width).size());
    const int64_t hidden = total_rows - content_rows;
    if (hidden <= 0)
        return 0;
    const int64_t pos = std::clamp<int64_t>(position_ms, 0, duration_ms);
    return static_cast<int>(hidden * pos / duration_ms);
}

static std::string LyricsFooter(const std::optional<Lyrics> &lyrics)
{
    if (!lyrics)
        return " y: close ";
    return " " + lyrics->source + (lyrics->synced ? " " : " · not synced ");
}

// Puts text centered in row of plane n, fitted to width columns
static void PutCentered(struct ncplane *n, int row, const std::string &text, int width)
{
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(n, &rows, &cols);
    std::string fitted = FitToWidth(text, width);
    int w = std::max(0, ncstrwidth(fitted.c_str(), nullptr, nullptr));
    ncplane_putstr_yx(n, row, (static_cast<int>(cols) - w) / 2, fitted.c_str());
}

// The bordered panel: beside the art, or centered when there is no art. For
// synced lyrics the current line is highlighted, with the lines before and
// after it fading out.
static void DrawLyricsPanel(struct ncplane *n, const std::optional<Lyrics> &lyrics, int anchor)
{
    ncplane_erase(n);
    ncplane_set_bg_rgb(n, theme.popup);

    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(n, &rows, &cols);
    const int inner = static_cast<int>(cols) - 4; // border and one space each side
    const int content_rows = static_cast<int>(rows) - 2;

    // Border, with the title on the top edge
    uint64_t border_channels = 0;
    ncchannels_set_fg_rgb(&border_channels, theme.violet);
    ncchannels_set_bg_rgb(&border_channels, theme.popup);
    ncplane_perimeter_rounded(n, 0, border_channels, 0);

    ncplane_set_fg_rgb(n, theme.strong);
    ncplane_set_styles(n, NCSTYLE_BOLD);
    PutCentered(n, 0, " Lyrics ", inner);
    ncplane_set_styles(n, NCSTYLE_NONE);

    if (content_rows <= 0)
        return;

    if (!lyrics)
    {
        ncplane_set_fg_rgb(n, theme.muted);
        PutCentered(n, 1 + (content_rows - 1) / 2, "No lyrics found", inner);
    }
    else
    {
        for (const LyricRow &line : VisibleLyricRows(*lyrics, anchor, 1, content_rows, inner))
        {
            if (!lyrics->synced)
                ncplane_set_fg_rgb(n, theme.text);
            else if (line.distance == 0)
            {
                ncplane_set_fg_rgb(n, theme.strong);
                ncplane_set_styles(n, NCSTYLE_BOLD);
            }
            else if (line.distance <= 2)
                ncplane_set_fg_rgb(n, theme.muted);
            else
                ncplane_set_fg_rgb(n, theme.faint);
            PutCentered(n, line.row, line.text, inner);
            ncplane_set_styles(n, NCSTYLE_NONE);
        }
    }

    // Footer: where the lyrics came from, and whether they follow the song
    const std::string footer = LyricsFooter(lyrics);
    ncplane_set_fg_rgb(n, theme.muted);
    if (static_cast<int>(footer.size()) <= inner)
        PutCentered(n, static_cast<int>(rows) - 1, footer, inner);
}

// Background for an overlay cell: a dark version of the album art underneath,
// so the art stays recognizable while text on it keeps its contrast. Falls back
// to plain dark where there is no art cell to read (pixel graphics, or the
// overlay reaching past the art).
static uint32_t OverlayBackdrop(struct ncplane *art, int art_y, int art_x)
{
    constexpr uint32_t kDark = 0x101016;
    if (!art)
        return kDark;
    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(art, &rows, &cols);
    if (art_y < 0 || art_x < 0 || art_y >= static_cast<int>(rows) || art_x >= static_cast<int>(cols))
        return kDark;

    uint16_t style = 0;
    uint64_t channels = 0;
    char *egc = ncplane_at_yx(art, art_y, art_x, &style, &channels);
    const bool blank = !egc || !*egc;
    free(egc);
    if (blank || ncchannels_bg_default_p(channels))
        return kDark;

    // Cell blitters draw two colors per cell (for example the upper and lower
    // half): average them, then keep about a third of the brightness
    uint32_t fg = ncchannels_fg_rgb(channels), bg = ncchannels_bg_rgb(channels);
    if (ncchannels_fg_default_p(channels))
        fg = bg;
    auto mix = [&](int shift)
    {
        const unsigned avg = (((fg >> shift) & 0xFF) + ((bg >> shift) & 0xFF)) / 2;
        return (avg * 34 / 100) << shift;
    };
    return mix(16) | mix(8) | mix(0);
}

// Lyrics over the album art: a short window of rows in the middle of the art on
// one tinted box, with a smaller box for the footer on the bottom row. The rest
// of the plane is transparent, so the art shows around the lyrics.
static void DrawLyricsOverlay(struct ncplane *n, struct ncplane *art, const LyricsGeometry &g,
                              const std::optional<Lyrics> &lyrics, int anchor, int content_rows,
                              bool tint_from_art)
{
    ncplane_erase(n);

    unsigned int rows = 0, cols = 0;
    ncplane_dim_yx(n, &rows, &cols);
    if (content_rows <= 0)
        return;
    const int first_row = std::max(1, (static_cast<int>(rows) - content_rows) / 2);
    const int text_width = static_cast<int>(cols) - 4;

    std::vector<LyricRow> lines;
    if (lyrics)
        lines = VisibleLyricRows(*lyrics, anchor, first_row, content_rows, text_width);
    else
        lines.push_back({first_row + (content_rows - 1) / 2, "No lyrics found", 1});

    // Draws a tinted box over columns [x0, x0 + width) of the given rows
    auto box = [&](int top, int bottom, int x0, int width)
    {
        for (int row = top; row <= bottom; ++row)
            for (int col = x0; col < x0 + width; ++col)
            {
                ncplane_set_bg_rgb(n, tint_from_art ? OverlayBackdrop(art, row, g.x + col - g.art_x)
                                                    : 0x101016);
                ncplane_set_bg_alpha(n, NCALPHA_OPAQUE);
                ncplane_putchar_yx(n, row, col, ' ');
            }
    };

    // Writes text centered in row over the box, keeping each cell's tint
    auto text = [&](int row, const std::string &s)
    {
        const int w = std::max(0, ncstrwidth(s.c_str(), nullptr, nullptr));
        int col = (static_cast<int>(cols) - w) / 2;
        size_t i = 0;
        while (i < s.size())
        {
            uint16_t style = 0;
            uint64_t channels = 0;
            char *under = ncplane_at_yx(n, row, col, &style, &channels);
            free(under);
            ncplane_set_bg_rgb(n, ncchannels_bg_rgb(channels));
            size_t used = 0;
            const int advance = ncplane_putegc_yx(n, row, col, s.c_str() + i, &used);
            if (advance <= 0 || used == 0)
                break;
            col += advance;
            i += used;
        }
    };

    if (!lines.empty())
    {
        int widest = 0, top = lines.front().row, bottom = lines.front().row;
        for (const LyricRow &line : lines)
        {
            widest = std::max(widest, ncstrwidth(line.text.c_str(), nullptr, nullptr));
            top = std::min(top, line.row);
            bottom = std::max(bottom, line.row);
        }
        const int width = std::min(static_cast<int>(cols), widest + 4);
        box(top, bottom, (static_cast<int>(cols) - width) / 2, width);

        for (const LyricRow &line : lines)
        {
            // Brighter than in the panel, since these sit on the art
            if (!lyrics)
                ncplane_set_fg_rgb8(n, 0xC0, 0xC0, 0xB8);
            else if (!lyrics->synced)
                ncplane_set_fg_rgb8(n, 0xE8, 0xE2, 0xD4);
            else if (line.distance == 0)
            {
                ncplane_set_fg_rgb8(n, 0xFF, 0xF4, 0xD6);
                ncplane_set_styles(n, NCSTYLE_BOLD);
            }
            else if (line.distance <= 1)
                ncplane_set_fg_rgb8(n, 0xC8, 0xC2, 0xB6);
            else
                ncplane_set_fg_rgb8(n, 0x9C, 0x98, 0x90);
            text(line.row, line.text);
            ncplane_set_styles(n, NCSTYLE_NONE);
        }
    }

    // Footer on the bottom row of the art
    const std::string footer = LyricsFooter(lyrics);
    const int footer_width = std::max(0, ncstrwidth(footer.c_str(), nullptr, nullptr));
    if (footer_width + 2 <= static_cast<int>(cols))
    {
        const int last = static_cast<int>(rows) - 1;
        box(last, last, (static_cast<int>(cols) - footer_width) / 2, footer_width);
        ncplane_set_fg_rgb8(n, 0x98, 0x98, 0x90);
        text(last, footer);
    }
}

// Draws the lyrics in the style and place given by g, or removes them when show
// is false. The plane is recreated whenever its place or style changes.
void DrawLyricsView(UIPlanes &planes, bool show, const std::optional<Lyrics> &lyrics, int anchor,
                    const LyricsGeometry &g, bool pixel_art)
{
    auto destroy = [&]()
    {
        if (planes.lyrics_plane)
        {
            ncplane_destroy(planes.lyrics_plane);
            planes.lyrics_plane = nullptr;
        }
    };

    if (!show || !planes.art_plane || g.rows <= 0 || g.cols <= 0)
    {
        destroy();
        return;
    }

    if (planes.lyrics_plane)
    {
        unsigned int rows = 0, cols = 0;
        int y = 0, x = 0;
        ncplane_dim_yx(planes.lyrics_plane, &rows, &cols);
        ncplane_yx(planes.lyrics_plane, &y, &x);
        if (planes.lyrics_style != g.style || y != g.y || x != g.x ||
            static_cast<int>(rows) != g.rows || static_cast<int>(cols) != g.cols)
        {
            destroy();
        }
    }

    if (!planes.lyrics_plane)
    {
        struct ncplane_options opts = {};
        opts.y = g.y;
        opts.x = g.x;
        opts.rows = g.rows;
        opts.cols = g.cols;
        planes.lyrics_plane = ncplane_create(planes.stdplane, &opts);
        if (!planes.lyrics_plane)
        {
            spdlog::error("Failed to create lyrics plane");
            return;
        }
        planes.lyrics_style = g.style;

        uint64_t base = 0;
        if (g.style == LyricsStyle::Panel)
        {
            // Opaque dark background, as the help overlay uses
            ncchannels_set_fg_rgb(&base, theme.text);
            ncchannels_set_bg_rgb(&base, theme.popup);
            ncplane_set_base(planes.lyrics_plane, " ", 0, base);
        }
        else
        {
            // Transparent, so the art shows wherever there is no lyric line
            ncchannels_set_fg_alpha(&base, NCALPHA_TRANSPARENT);
            ncchannels_set_bg_alpha(&base, NCALPHA_TRANSPARENT);
            ncplane_set_base(planes.lyrics_plane, "", 0, base);
        }
    }

    ncplane_move_top(planes.lyrics_plane);
    if (g.style == LyricsStyle::Panel)
        DrawLyricsPanel(planes.lyrics_plane, lyrics, anchor);
    else
        DrawLyricsOverlay(planes.lyrics_plane, planes.art_plane, g, lyrics, anchor,
                          LyricsContentRows(g), !pixel_art);
}

// Plays the selected track and closes the playlist view
static void PlaySelected(AudioPlayer &player, Playlist &playlist, size_t selected, bool &show_playlist)
{
    if (selected < playlist.size())
    {
        playlist.bringForward(selected);
        JumpToTrack(player, playlist, selected, +1);
        show_playlist = false;
    }
}

bool HandleCommand(char32_t ch,
                   AudioPlayer &player,
                   Playlist &playlist,
                   bool &running,
                   bool &show_help,
                   bool &show_info,
                   bool &show_playlist,
                   bool &show_lyrics,
                   bool &show_log,
                   bool &show_spectrum,
                   LyricsLayout &lyrics_layout,
                   size_t &playlist_cursor,
                   int playlist_rows,
                   RepeatMode &repeat)
{
    // Shows or hides a view. The log covers the others, so with the log open
    // their keys close it and show the view.
    const auto toggle = [&show_log](bool &view)
    {
        view = show_log || !view;
        show_log = false;
    };
    // Moves the selection in the playlist, if that is on the screen
    const auto moveCursor = [&](long tracks)
    {
        if (show_playlist && !show_log)
        {
            playlist_cursor = MoveCursor(playlist_cursor, tracks, playlist.size());
        }
    };

    switch (ch)
    {
    case 'q':
    case 'Q':
        running = false;
        break;
    case 'h':
    case 'H':
        toggle(show_help);
        show_info = false; // Only one pop-up at a time
        break;
    case 'i':
    case 'I':
        toggle(show_info);
        show_help = false;
        break;
    case 't':
    case 'T':
        show_log = !show_log;
        break;
    case NCKEY_ESC:
        // Close the topmost overlay: the log, help or song info, then the playlist or lyrics
        if (show_log)
        {
            show_log = false;
        }
        else if (show_help || show_info)
        {
            show_help = false;
            show_info = false;
        }
        else if (show_playlist)
        {
            show_playlist = false;
        }
        else
        {
            show_lyrics = false;
        }
        break;
    case 's':
    case 'S':
        player.stop();
        break;
    case 'u':
    case 'U':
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
    case '=':
    case NCKEY_UP:
        player.setVolume(std::min(1.0f, player.getVolume() + 0.05f));
        break;
    case '-':
    case '_':
    case NCKEY_DOWN:
        player.setVolume(std::max(0.0f, player.getVolume() - 0.05f));
        break;
    case 'f':
    case 'F':
    case NCKEY_RIGHT:
        player.seek(player.getPosition() + 10 * 1000LL);
        break;
    case 'b':
    case 'B':
    case NCKEY_LEFT:
        player.seek(std::max(0LL, player.getPosition() - 10 * 1000LL));
        break;
    case 'n':
    case 'N':
        if (const auto next = playlist.nextIndex())
        {
            JumpToTrack(player, playlist, *next, +1);
        }
        break;
    case 'p':
    case 'P':
        if (const auto previous = playlist.previousIndex())
        {
            JumpToTrack(player, playlist, *previous, -1);
        }
        break;
    case 'z':
    case 'Z':
        playlist.setShuffle(!playlist.shuffled());
        break;
    case 'r':
    case 'R':
        // Off, all, one, and off again
        repeat = repeat == RepeatMode::Off   ? RepeatMode::All
                 : repeat == RepeatMode::All ? RepeatMode::One
                                             : RepeatMode::Off;
        break;
    case 'l':
    case 'L':
        // Toggle playlist view
        toggle(show_playlist);
        if (show_playlist)
        {
            // Initialize cursor to current playing track
            playlist_cursor = playlist.currentIndex();
            show_lyrics = false; // The two panels share the art area
        }
        break;
    case 'y':
    case 'Y':
        // Toggle lyrics view
        toggle(show_lyrics);
        if (show_lyrics)
        {
            show_playlist = false;
        }
        break;
    case 'e':
    case 'E':
        toggle(show_spectrum);
        break;
    case 'v':
    case 'V':
        // Switch the lyrics between beside the art and over it, showing them
        // if they were hidden
        lyrics_layout = lyrics_layout == LyricsLayout::Beside ? LyricsLayout::Over
                                                               : LyricsLayout::Beside;
        show_lyrics = true;
        show_playlist = false;
        show_log = false;
        break;
    case 'j':
    case 'J':
        moveCursor(1);
        break;
    case 'k':
    case 'K':
        moveCursor(-1);
        break;
    case NCKEY_PGDOWN:
        moveCursor(playlist_rows);
        break;
    case NCKEY_PGUP:
        moveCursor(-playlist_rows);
        break;
    case NCKEY_HOME:
        moveCursor(-static_cast<long>(playlist.size()));
        break;
    case NCKEY_END:
        moveCursor(static_cast<long>(playlist.size()));
        break;
    case NCKEY_ENTER:
    case '\n':
    case '\r':
        if (show_playlist && !show_log)
        {
            PlaySelected(player, playlist, playlist_cursor, show_playlist);
        }
        break;
    default:
        break;
    }
    return running;
}

// Handles a key while the user types a search: letters are text, not commands.
// Returns whether the search goes on.
static bool HandleSearchKey(const KeyPress &key, ActiveSearch &active, AudioPlayer &player, Playlist &playlist,
                            bool &show_playlist, bool &show_lyrics, PlaylistPosition &position)
{
    PlaylistSearch &search = active.search;
    switch (key.id)
    {
    case NCKEY_ESC:
        position = active.position;
        show_playlist = active.show_playlist;
        show_lyrics = active.show_lyrics;
        return false;
    case NCKEY_ENTER:
    case '\n':
    case '\r':
        if (search.query().empty())
        {
            return false;
        }
        if (!search.matches().empty())
        {
            PlaySelected(player, playlist, position.cursor, show_playlist);
            return false;
        }
        break;
    case NCKEY_DOWN:
        position.cursor = search.after(position.cursor).value_or(position.cursor);
        break;
    case NCKEY_UP:
        position.cursor = search.before(position.cursor).value_or(position.cursor);
        break;
    case NCKEY_BACKSPACE:
    case 0x08:
    case 0x7F:
        search.erase();
        position.cursor = search.from(active.position.cursor).value_or(active.position.cursor);
        break;
    default:
        if (!key.text.empty())
        {
            search.type(key.text);
            position.cursor = search.from(active.position.cursor).value_or(active.position.cursor);
        }
        break;
    }
    return true;
}

// Whether a place on the screen is on a plane, and if so, the row and column in it
static bool IsOnPlane(const struct ncplane *plane, int &row, int &column)
{
    return plane && ncplane_translate_abs(plane, &row, &column);
}

// Scrolls the playlist with the wheel. A left click plays the track or goes to
// the place in the song that it is on.
static void HandleMouse(const KeyPress &key, const UIPlanes &planes, AudioPlayer &player, Playlist &playlist,
                        bool &show_playlist, bool show_log, PlaylistPosition &position)
{
    if (show_log)
    {
        return; // It covers everything
    }
    const int visible_rows = PlaylistRows(planes);
    if (key.id == NCKEY_SCROLL_UP || key.id == NCKEY_SCROLL_DOWN)
    {
        if (show_playlist)
        {
            constexpr long kWheelRows = 3;
            ScrollRows(position, key.id == NCKEY_SCROLL_UP ? -kWheelRows : kWheelRows, playlist.size(), visible_rows);
        }
        return;
    }
    if (key.id != NCKEY_BUTTON1)
    {
        return;
    }

    int row = key.row, column = key.column;
    if (IsOnPlane(planes.popup_plane, row, column))
    {
        return; // The help or song info covers what is below it
    }
    row = key.row;
    column = key.column;
    if (show_playlist && IsOnPlane(planes.playlist_plane, row, column))
    {
        unsigned int columns = 0;
        ncplane_dim_yx(planes.playlist_plane, nullptr, &columns);
        const auto track = TrackOnRow(position, row - 1, playlist.size(), visible_rows);
        if (track && column > 0 && column < static_cast<int>(columns) - 1)
        {
            position.cursor = *track;
            PlaySelected(player, playlist, *track, show_playlist);
        }
        return;
    }
    row = key.row;
    column = key.column;
    if (IsOnPlane(planes.status_plane, row, column) && row == kProgressRow)
    {
        unsigned int columns = 0;
        ncplane_dim_yx(planes.status_plane, nullptr, &columns);
        if (const auto time = ProgressBarTime(ProgressBarPlace(static_cast<int>(columns)), column, player.getDuration()))
        {
            player.seek(*time);
        }
    }
}

// Starts the next track once the current one has played to its end.
// Returns true when there is nothing left to play.
bool CheckAutoAdvance(AudioPlayer &player, Playlist &playlist, RepeatMode repeat)
{
    return AdvanceIfFinished(player, playlist, repeat);
}

// The text a key types, which depends on Shift and the keyboard's layout; empty
// for shortcuts and keys such as the arrows
static std::string TypedText(const ncinput &input)
{
    if (input.modifiers & (NCKEY_MOD_ALT | NCKEY_MOD_CTRL | NCKEY_MOD_SUPER | NCKEY_MOD_HYPER | NCKEY_MOD_META))
    {
        return "";
    }
    std::string text;
    for (const uint32_t character : input.eff_text)
    {
        if (character == 0)
        {
            break;
        }
        // Not the arrows and the like, nor keys the terminal numbers in the
        // private use area
        unsigned char utf8[8] = {};
        const bool is_private = character >= 0xE000 && character <= 0xF8FF;
        if (character <= 0x10FFFF && !is_private && notcurses_ucs32_to_utf8(&character, 1, utf8, sizeof(utf8)) > 0)
        {
            text += reinterpret_cast<const char *>(utf8);
        }
    }
    const bool is_control = text.size() == 1 && (static_cast<unsigned char>(text[0]) < 0x20 || text[0] == 0x7F);
    return is_control ? "" : text;
}

// Returns the next key or mouse button pressed, waiting until deadline (on
// CLOCK_MONOTONIC; null for no wait); its id is 0 if there is none. Terminals with the kitty keyboard
// protocol also report keys being released, which must not count as another
// press.
static KeyPress ReadKeyPress(struct notcurses *context, const struct timespec *deadline)
{
    const struct timespec no_wait = {0, 0};
    for (;;)
    {
        ncinput ni = {};
        const char32_t ch = notcurses_get(context, deadline ? deadline : &no_wait, &ni);
        if (ch == static_cast<char32_t>(-1) || ch == NCKEY_EOF)
        {
            // Input failed or ended, and will report that again at once every
            // time: don't spin
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            return {};
        }
        if (ch == 0 || ni.evtype != NCTYPE_RELEASE)
        {
            return {ch, ni.y, ni.x, TypedText(ni)};
        }
    }
}

static KeyPress WaitForKey(struct notcurses *context, int timeout_ms)
{
    // notcurses_get takes the time to give up at, not how long to wait
    struct timespec deadline = {};
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_nsec += timeout_ms * 1000000L;
    deadline.tv_sec += deadline.tv_nsec / 1000000000L;
    deadline.tv_nsec %= 1000000000L;
    return ReadKeyPress(context, &deadline);
}

static KeyPress NextKey(struct notcurses *context)
{
    return ReadKeyPress(context, nullptr);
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
    cxxopts::Options options("tui-player",
                             "TUI Player - Play audio playlists");

    // clang-format off
    options.add_options()
        ("playlist", "Playlist file to play", cxxopts::value<std::string>())
        ("f,file", "Play a single audio file", cxxopts::value<std::string>())
        ("stdin", "Read playlist from stdin")
        ("r,repeat", "Repeat playlist")
        ("volume", "Volume to start with, 0 to 100 (default: 25)", cxxopts::value<std::string>())
        ("resume", "Continue where either player last quit")
        ("lyrics", "Show the lyrics panel at startup")
        ("lyrics-layout", "Lyrics beside the album art (space permitting) or over it (beside|over) (default: beside)",
         cxxopts::value<std::string>())
        ("spectrum", "Show the spectrum of the music at startup")
        ("b,blitter", "Image blitter for album art (default|ascii|half|quad|sextant|braille|pixel) (default: default)",
         cxxopts::value<std::string>())
        ("theme", "Colors: the terminal's own, or a built-in theme (terminal|dark|light|nord|gruvbox|solarized-light) (default: terminal)",
         cxxopts::value<std::string>())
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
        std::cout << "tui-player " VIBE_PLAYER_VERSION << std::endl;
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
    const OptionValue repeat_option = settings->choose("repeat", given_switch("repeat", "all", "off"), "off");
    const std::optional<RepeatMode> usual_repeat = ParseRepeat(repeat_option.value);
    if (!usual_repeat)
    {
        std::cerr << "Error: " << repeat_option.source << " must be off, all or one" << std::endl;
        return EXIT_FAILURE;
    }
    RepeatMode repeat = *usual_repeat;

    const OptionValue lyrics_option = settings->choose("lyrics", given_switch("lyrics", "on", "off"), "off");
    const std::optional<bool> lyrics_at_start = ParseSwitch(lyrics_option.value);
    if (!lyrics_at_start)
    {
        std::cerr << "Error: " << lyrics_option.source << " must be on or off" << std::endl;
        return EXIT_FAILURE;
    }

    const OptionValue spectrum_option = settings->choose("spectrum", given_switch("spectrum", "on", "off"), "off");
    const std::optional<bool> spectrum_at_start = ParseSwitch(spectrum_option.value);
    if (!spectrum_at_start)
    {
        std::cerr << "Error: " << spectrum_option.source << " must be on or off" << std::endl;
        return EXIT_FAILURE;
    }

    LyricsLayout initial_lyrics_layout = LyricsLayout::Beside;
    {
        const OptionValue option = settings->choose("lyrics-layout", given("lyrics-layout"), "beside");
        std::string layout = option.value;
        std::transform(layout.begin(), layout.end(), layout.begin(), ::tolower);
        if (layout == "beside")
            initial_lyrics_layout = LyricsLayout::Beside;
        else if (layout == "over")
            initial_lyrics_layout = LyricsLayout::Over;
        else
        {
            std::cerr << "Error: " << option.source << " must be 'beside' or 'over'" << std::endl;
            return EXIT_FAILURE;
        }
    }

    // Parse blitter selection
    const OptionValue blitter_option = settings->choose("blitter", given("blitter"), "default");
    std::optional<ncblitter_e> parsed_blitter = ParseBlitter(blitter_option.value);
    if (!parsed_blitter)
    {
        std::cerr << "Error: " << blitter_option.source << " must be default, ascii, half, quad, sextant, braille or pixel"
                  << std::endl;
        return EXIT_FAILURE;
    }

    const OptionValue theme_option = settings->choose("theme", given("theme"), kTerminalTheme);
    std::string theme_name = theme_option.value;
    std::transform(theme_name.begin(), theme_name.end(), theme_name.begin(), ::tolower);
    const std::optional<Theme> builtin_theme = BuiltInTheme(theme_name);
    if (!builtin_theme && theme_name != kTerminalTheme)
    {
        std::cerr << "Error: " << theme_option.source << " must be " << kTerminalTheme;
        for (const std::string &name : BuiltInThemes())
        {
            std::cerr << (name == BuiltInThemes().back() ? " or " : ", ") << name;
        }
        std::cerr << std::endl;
        return EXIT_FAILURE;
    }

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

        // Reopen stdin to /dev/tty for keyboard input
        if (!freopen("/dev/tty", "r", stdin))
        {
            std::cerr << "Warning: Could not reopen stdin for keyboard input" << std::endl;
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
        session = ChooseSession(resume, /*may_ask=*/true);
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

    AudioPlayer player;
    player.setVolume(*volume);

    // Setup signal handlers
    atexit(Cleanup);
    signal(SIGINT, SignalHandler);
    signal(SIGTERM, SignalHandler);
    signal(SIGHUP, SignalHandler); // The terminal was closed

    // Load the first track that can be played
    if (!LoadFirstPlayable(player, playlist, session.has_value()))
    {
        std::cerr << "Error: None of the tracks could be loaded (details in ~/.cache/tui-player/tui-player.log)"
                  << std::endl;
        return EXIT_FAILURE;
    }

    if (session)
    {
        if (playlist.currentIndex() == resume_index)
        {
            player.seek(session->position_ms);
        }
        if (!result.contains("repeat"))
        {
            repeat = session->repeat;
        }
    }

    // Clear screen before starting TUI
    std::cout << "\033[2J\033[H" << std::flush;

    // Initialize notcurses for interactive mode
    notcurses_options opts = {};
    opts.flags = NCOPTION_SUPPRESS_BANNERS | NCOPTION_NO_ALTERNATE_SCREEN;
    nc = notcurses_init(&opts, nullptr);
    if (!nc)
    {
        std::cerr << "Error: Failed to initialize notcurses" << std::endl;
        return EXIT_FAILURE;
    }

    // notcurses has put its own handlers in place, which end the program at once.
    // Keep them for crashes, but quit normally on these, to save the session.
    signal(SIGINT, SignalHandler);
    signal(SIGTERM, SignalHandler);
    signal(SIGHUP, SignalHandler);

    if (notcurses_mice_enable(nc, NCMICE_BUTTON_EVENT) != 0)
    {
        spdlog::info("No mouse support in this terminal");
    }

    // The terminal's graphics support is only known once notcurses has started
    const ncblitter_e selected_blitter = ResolveBlitter(nc, *parsed_blitter);
    spdlog::info("Selected blitter: {} (requested: {})", BlitterName(selected_blitter),
                 BlitterName(*parsed_blitter));

    theme = builtin_theme ? *builtin_theme : ThemeFromTerminal(ReadTerminalColors(nc));

    UIPlanes planes;
    planes.stdplane = notcurses_stdplane(nc);
    ncplane_set_base(planes.stdplane, "", 0, ScreenChannels());

    // Clear and render initial display
    ncplane_erase(planes.stdplane);
    notcurses_render(nc);

    bool show_spectrum = *spectrum_at_start;
    Spectrum spectrum;

    // Lambda to create/recreate planes
    auto createPlanes = [&]() {
        // Destroy old planes if they exist
        if (planes.status_plane) ncplane_destroy(planes.status_plane);
        if (planes.popup_plane) ncplane_destroy(planes.popup_plane);
        if (planes.art_plane) ncplane_destroy(planes.art_plane);
        if (planes.spectrum_plane) ncplane_destroy(planes.spectrum_plane);
        if (planes.playlist_plane) ncplane_destroy(planes.playlist_plane);
        if (planes.lyrics_plane) ncplane_destroy(planes.lyrics_plane);
        if (planes.log_plane) ncplane_destroy(planes.log_plane);

        // Reset to nullptr to avoid using stale pointers
        planes.status_plane = nullptr;
        planes.popup_plane = nullptr;
        planes.art_plane = nullptr;
        planes.spectrum_plane = nullptr;
        planes.playlist_plane = nullptr;
        planes.lyrics_plane = nullptr; // Recreated at the new size when next drawn
        planes.log_plane = nullptr;    // Likewise

        // Get current dimensions
        unsigned int rows = 0, cols = 0;
        ncplane_dim_yx(planes.stdplane, &rows, &cols);

        // Minimum terminal size check
        const unsigned int MIN_ROWS = 15;
        const unsigned int MIN_COLS = 30;

        if (rows < MIN_ROWS || cols < MIN_COLS)
        {
            spdlog::warn("Terminal too small ({}x{}), minimum is {}x{}", cols, rows, MIN_COLS, MIN_ROWS);
            // Display error message on stdplane
            ncplane_erase(planes.stdplane);
            UseScreenBackground(planes.stdplane);
            ncplane_set_fg_rgb(planes.stdplane, theme.stopped);
            std::string error_msg = "Terminal too small!";
            std::string min_msg = "Minimum: " + std::to_string(MIN_COLS) + "x" + std::to_string(MIN_ROWS);
            if (rows >= 2 && cols >= error_msg.length())
            {
                ncplane_putstr_yx(planes.stdplane, rows / 2, (cols - error_msg.length()) / 2, error_msg.c_str());
            }
            if (rows >= 3 && cols >= min_msg.length())
            {
                ncplane_putstr_yx(planes.stdplane, rows / 2 + 1, (cols - min_msg.length()) / 2, min_msg.c_str());
            }
            notcurses_render(nc);
            return;
        }

        // Status plane (7 lines at bottom - 8)
        struct ncplane_options status_opts = {};
        status_opts.y = rows >= 8 ? rows - 8 : 0;
        status_opts.x = 0;
        status_opts.rows = std::min(7u, rows > 0 ? rows - 1 : 1);
        status_opts.cols = cols;
        planes.status_plane = ncplane_create(planes.stdplane, &status_opts);
        if (!planes.status_plane)
        {
            spdlog::error("Failed to create status plane");
            return;
        }
        ncplane_set_base(planes.status_plane, "", 0, ScreenChannels());

        // Album art plane - use ncvisual_geom for correct aspect ratio
        const int spectrum_rows = show_spectrum ? SpectrumRows(static_cast<int>(rows)) : 0;
        int available_rows = static_cast<int>(rows) - 12 - spectrum_rows;
        int art_rows = std::min(30, available_rows);
        art_rows = std::max(5, art_rows);
        int art_cols = art_rows; // Default 1:1

        // Use ncvisual_geom to calculate proper dimensions if we have album art
        if (planes.album_art_visual)
        {
            struct ncvgeom geom = {};
            struct ncvisual_options temp_vopts = {};
            temp_vopts.scaling = NCSCALE_SCALE;
            temp_vopts.blitter = NCBLIT_2x1;  // Match the rendering blitter

            if (ncvisual_geom(nc, planes.album_art_visual, &temp_vopts, &geom) == 0)
            {
                spdlog::debug("Image geometry: {}x{} pixels, rendered as {}x{} cells",
                    geom.pixx, geom.pixy, geom.rcellx, geom.rcelly);

                // Calculate aspect ratio from ncvisual_geom rendered cells
                // notcurses calculates the correct cell ratio for this image+blitter+terminal
                if (geom.rcellx > 0 && geom.rcelly > 0)
                {
                    // Scale the rendered geometry to our desired height
                    float scale = (float)art_rows / (float)geom.rcelly;
                    art_cols = (int)(geom.rcellx * scale);

                    spdlog::debug("Calculated plane dimensions: {}x{} cells (scaled from rendered {}x{})",
                        art_cols, art_rows, geom.rcellx, geom.rcelly);
                }
            }
            else
            {
                spdlog::warn("ncvisual_geom failed, using default 1:1 aspect");
            }
        }

        art_cols = std::min(art_cols, static_cast<int>(cols * 0.8));
        art_cols = std::max(10, art_cols);

        spdlog::debug("Final art plane dimensions: {}x{} cells", art_cols, art_rows);

        struct ncplane_options art_opts = {};
        art_opts.y = 2;
        art_opts.x = cols > static_cast<unsigned>(art_cols) ? (cols - art_cols) / 2 : 0;
        art_opts.rows = art_rows;
        art_opts.cols = art_cols;
        planes.art_plane = ncplane_create(planes.stdplane, &art_opts);
        if (!planes.art_plane)
        {
            spdlog::error("Failed to create art plane");
            return;
        }
        ncplane_set_base(planes.art_plane, "", 0, ScreenChannels());

        // Spectrum plane, with an empty row above and below it
        if (spectrum_rows > 0)
        {
            struct ncplane_options spectrum_opts = {};
            spectrum_opts.y = static_cast<int>(rows) - 9 - spectrum_rows;
            spectrum_opts.rows = spectrum_rows;
            spectrum_opts.cols = cols;
            planes.spectrum_plane = ncplane_create(planes.stdplane, &spectrum_opts);
            if (!planes.spectrum_plane)
            {
                spdlog::error("Failed to create spectrum plane");
                return;
            }
            ncplane_set_base(planes.spectrum_plane, "", 0, ScreenChannels());
        }

        // Playlist plane - overlay on album art, leave status bar visible
        struct ncplane_options playlist_opts = {};
        int playlist_height = art_rows;  // Use same height as album art
        int playlist_width = std::min(60, static_cast<int>(cols * 0.7));  // 70% of screen width, max 60 cols
        playlist_opts.y = art_opts.y;  // Align with album art
        playlist_opts.x = (cols - playlist_width) / 2;  // Center horizontally
        playlist_opts.rows = playlist_height;
        playlist_opts.cols = playlist_width;
        planes.playlist_plane = ncplane_create(planes.stdplane, &playlist_opts);
        if (!planes.playlist_plane)
        {
            spdlog::error("Failed to create playlist plane");
            return;
        }

        // Clear and move playlist plane to bottom so it doesn't obscure album art initially
        ncplane_erase(planes.playlist_plane);
        ncplane_move_bottom(planes.playlist_plane);
    };

    // Extract album art for first track before creating planes
    size_t current_track_index = playlist.currentIndex();
    RemoveLegacyAlbumArtFiles();
    planes.album_art_visual = LoadAlbumArt(playlist.current().filepath);
    spdlog::info("Album art: {}", planes.album_art_visual ? "loaded" : "none");

    // Lyrics for the current track, from a .lrc file or the file's tags
    std::optional<Lyrics> lyrics = LoadLyrics(playlist.current().filepath);
    spdlog::info("Lyrics: {}", lyrics ? lyrics->source : "none");

    // Create initial planes (after loading album art)
    createPlanes();

    // Main event loop
    bool running = true;
    bool ended = false; // the playlist has been played to its end
    size_t saved_index = playlist.currentIndex();
    bool show_help = false;

    // Song info pop-up, and its contents once read for the current track
    bool show_info = false;
    std::optional<std::vector<InfoEntry>> track_info;

    // Playlist view state
    bool show_playlist = false;           // Is playlist view visible
    PlaylistPosition playlist_position;
    std::optional<ActiveSearch> search;   // While one is being typed

    // Log view state
    bool show_log = false;
    LogTail log(LogPath());

    // Lyrics view state
    bool show_lyrics = *lyrics_at_start;
    LyricsLayout lyrics_layout = initial_lyrics_layout;
    int lyrics_anchor = INT_MIN;          // What the lyrics panel last showed (see LyricsAnchor)
    // Without graphics support, the pixel blitter falls back to characters
    const bool pixel_art = selected_blitter == NCBLIT_PIXEL && notcurses_canpixel(nc);
    auto lyricsGeometry = [&]() {
        return ComputeLyricsGeometry(planes, show_lyrics, lyrics_layout);
    };
    // Whether the help, the song info, the playlist or the lyrics are on top of the album art
    auto artCovered = [&]() {
        return planes.art_plane &&
               (show_help || show_info || show_playlist ||
                (show_lyrics && lyricsGeometry().style == LyricsStyle::Overlay));
    };
    auto last_spectrum = std::chrono::steady_clock::now();
    auto drawSpectrum = [&]() {
        if (!planes.spectrum_plane)
            return;
        const auto now = std::chrono::steady_clock::now();
        DrawSpectrum(planes.spectrum_plane, spectrum, player, std::chrono::duration<double>(now - last_spectrum).count());
        last_spectrum = now;
    };
    auto drawLyrics = [&]() {
        if (!planes.art_plane)
            return;
        const LyricsGeometry g = lyricsGeometry();
        // The art moves left to make room when the lyrics go beside it
        int art_y = 0, art_x = 0;
        ncplane_yx(planes.art_plane, &art_y, &art_x);
        if (art_x != g.art_x)
            ncplane_move_yx(planes.art_plane, art_y, g.art_x);
        lyrics_anchor = LyricsAnchor(lyrics, player.getPosition(), player.getDuration(),
                                     LyricsContentRows(g), LyricsTextWidth(g));
        DrawLyricsView(planes, show_lyrics, lyrics, lyrics_anchor, g, pixel_art && !artCovered());
    };

    // Start playing automatically
    player.play();

    // Track terminal dimensions for resize detection
    unsigned int last_rows = 0, last_cols = 0;
    ncplane_dim_yx(planes.stdplane, &last_rows, &last_cols);

    // Track state for detecting changes
    bool needs_full_redraw = true;  // Full redraw needed (track change, resize, help toggle)
    std::optional<KeyPress> waiting_click; // To handle after the next redraw

    while (running && !signal_received)
    {
        {
            unsigned int current_rows = 0, current_cols = 0;
            ncplane_dim_yx(planes.stdplane, &current_rows, &current_cols);

            if (current_rows != last_rows || current_cols != last_cols)
            {
                spdlog::debug("Terminal resized from {}x{} to {}x{}", last_cols, last_rows, current_cols, current_rows);
                last_rows = current_rows;
                last_cols = current_cols;

                // Recreate planes with new dimensions
                createPlanes();

                needs_full_redraw = true;
            }
        }

        // Check if track changed and load new album art
        if (playlist.currentIndex() != current_track_index)
        {
            current_track_index = playlist.currentIndex();

            // Cleanup old album art
            if (planes.album_art_visual)
            {
                ncvisual_destroy(planes.album_art_visual);
                planes.album_art_visual = nullptr;
            }

            // Extract and load new album art
            planes.album_art_visual = LoadAlbumArt(playlist.current().filepath);
            spdlog::info("Album art: {}", planes.album_art_visual ? "loaded" : "none");

            // Size the art area for this cover's shape (or the square default
            // when there is none), as at startup and on resize
            createPlanes();

            track_info.reset();
            lyrics = LoadLyrics(playlist.current().filepath);
            spdlog::info("Lyrics: {}", lyrics ? lyrics->source : "none");
            needs_full_redraw = true;
        }

        // Render based on what needs updating. In a terminal that is too small
        // there are no planes, only a message.
        if (show_log && planes.art_plane)
        {
            // Write out what is still in memory, so the log is up to date
            spdlog::default_logger()->flush();
            if (log.update() || needs_full_redraw)
            {
                ncplane_erase(planes.art_plane); // An image would hide the log
                DrawLogView(planes, log);
                notcurses_render(nc);
                needs_full_redraw = false;
            }
        }
        else if (needs_full_redraw)
        {
            // An image hides anything drawn over it, so the art is drawn with
            // characters while something covers it
            const ncblitter_e art_blitter =
                pixel_art && artCovered() ? NCBLIT_DEFAULT : selected_blitter;
            if (show_info && !track_info)
            {
                track_info = LoadTrackInfo(playlist.current());
            }
            if (planes.log_plane)
            {
                ncplane_destroy(planes.log_plane);
                planes.log_plane = nullptr;
            }
            DrawUI(planes, player, playlist, repeat, show_help, show_info ? &*track_info : nullptr, art_blitter);

            drawSpectrum();

            // Draw playlist overlay if visible, otherwise move it to bottom of stack
            if (show_playlist && planes.playlist_plane)
            {
                // Move playlist to top so it's visible over album art
                ncplane_move_top(planes.playlist_plane);

                // Keep the selected track in view, also after a resize
                ScrollToCursor(playlist_position, playlist.size(), PlaylistRows(planes));
                DrawPlaylistView(planes.playlist_plane, playlist,
                                playlist_position.cursor, playlist_position.scroll,
                                search ? &search->search : nullptr);
            }
            else if (planes.playlist_plane)
            {
                // Move playlist to bottom of stack so it doesn't obscure album art
                ncplane_move_bottom(planes.playlist_plane);
                ncplane_erase(planes.playlist_plane);
            }

            drawLyrics();

            // The help or song info stays above the playlist and lyrics
            if (planes.popup_plane)
            {
                ncplane_move_top(planes.popup_plane);
            }

            notcurses_render(nc);

            needs_full_redraw = false;
        }
        else
        {
            DrawStatusUpdate(planes.status_plane, player, playlist, repeat);
            drawSpectrum();

            // Move the lyrics on when the song reaches the next line
            if (show_lyrics && planes.art_plane &&
                [&]() {
                    const LyricsGeometry g = lyricsGeometry();
                    return LyricsAnchor(lyrics, player.getPosition(), player.getDuration(),
                                        LyricsContentRows(g), LyricsTextWidth(g));
                }() != lyrics_anchor)
            {
                drawLyrics();
                if (planes.popup_plane)
                {
                    ncplane_move_top(planes.popup_plane);
                }
            }

            notcurses_render(nc);
        }

        // Wait up to 100 ms for a key, or less while the spectrum moves, then take
        // every key already typed before drawing again, so held keys don't pile up
        const bool spectrum_moves = planes.spectrum_plane && !show_log && (player.isPlaying() || !spectrum.isFlat());
        const int wait_ms = spectrum_moves ? 33 : 100;
        for (KeyPress key = waiting_click ? *std::exchange(waiting_click, std::nullopt) : WaitForKey(nc, wait_ms);
             key.id != 0 && running; key = NextKey(nc))
        {
            const char32_t ch = key.id;
            if (nckey_mouse_p(ch) && needs_full_redraw)
            {
                // The mouse is on something that is about to change: draw first,
                // so that a click never lands on what isn't on the screen yet
                waiting_click = key;
                break;
            }

            // Store previous overlay state to detect toggles
            bool prev_show_help = show_help;
            bool prev_show_info = show_info;
            bool prev_show_playlist = show_playlist;
            bool prev_show_lyrics = show_lyrics;
            bool prev_show_log = show_log;
            const bool prev_show_spectrum = show_spectrum;
            LyricsLayout prev_lyrics_layout = lyrics_layout;
            const PlaylistPosition prev_position = playlist_position;

            if (nckey_mouse_p(ch))
            {
                HandleMouse(key, planes, player, playlist, show_playlist, show_log, playlist_position);
            }
            else if (search)
            {
                if (!HandleSearchKey(key, *search, player, playlist, show_playlist, show_lyrics, playlist_position))
                {
                    search.reset();
                }
                needs_full_redraw = true;
            }
            else if (key.text == "/")
            {
                search = ActiveSearch{PlaylistSearch(playlist.tracks()), playlist_position, show_playlist, show_lyrics};
                if (!show_playlist)
                {
                    playlist_position.cursor = playlist.currentIndex();
                    search->position.cursor = playlist_position.cursor;
                }
                show_playlist = true;
                show_lyrics = false; // The two panels share the art area
                show_help = false;
                show_info = false;
                show_log = false;
                needs_full_redraw = true;
            }
            else
            {
                HandleCommand(ch, player, playlist, running, show_help, show_info, show_playlist, show_lyrics,
                              show_log, show_spectrum, lyrics_layout, playlist_position.cursor, PlaylistRows(planes), repeat);
            }

            if (!show_playlist)
            {
                search.reset(); // A click on a track ends it too
            }

            if (show_spectrum != prev_show_spectrum)
            {
                createPlanes(); // The album art makes room for it
                needs_full_redraw = true;
            }

            // Full redraw needed if help toggled, playlist toggled, or track changed
            // For other commands (volume, seek, play/pause), status update is sufficient
            const bool view_changed =
                show_help != prev_show_help || show_info != prev_show_info ||
                show_playlist != prev_show_playlist || show_log != prev_show_log ||
                show_lyrics != prev_show_lyrics || lyrics_layout != prev_lyrics_layout ||
                ch == 'n' || ch == 'N' || ch == 'p' || ch == 'P' || ch == 'l' || ch == 'L';
            const bool playlist_navigated =
                playlist_position.cursor != prev_position.cursor || playlist_position.scroll != prev_position.scroll;
            if (view_changed || playlist_navigated)
            {
                needs_full_redraw = true;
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

    // Cleanup
    if (planes.album_art_visual)
    {
        ncvisual_destroy(planes.album_art_visual);
    }
    ncplane_destroy(planes.art_plane);
    if (planes.popup_plane) ncplane_destroy(planes.popup_plane);
    ncplane_destroy(planes.status_plane);
    if (planes.playlist_plane)
    {
        ncplane_destroy(planes.playlist_plane);
    }
    if (planes.lyrics_plane)
    {
        ncplane_destroy(planes.lyrics_plane);
    }
    if (planes.log_plane)
    {
        ncplane_destroy(planes.log_plane);
    }

    // Clear the screen before stopping
    ncplane_erase(planes.stdplane);
    notcurses_render(nc);

    notcurses_stop(nc);
    nc = nullptr;

    player.cleanup();

    // Final terminal cleanup
    std::cout << "\033[2J\033[H" << std::flush;  // Clear screen and move cursor to home

    return EXIT_SUCCESS;
}

int main(int argc, char *argv[])
{
    // Report anything unexpected (filesystem, out of memory) as an error. Left
    // uncaught it would call std::terminate and dump core. The UI has to stop
    // first, or it would wipe the message.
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
