/*
 * vibe-player
 * list/src/chat_screen.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "chat_screen.h"

#include "chat_history.h"
#include "line_editor.h"
#include "playlist_view.h"
#include "run_program.h"
#include "terminal_ui.h"
#include "text_util.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include <notcurses/notcurses.h>

namespace
{
constexpr int kMinRows = 10;
constexpr int kMinColumns = 30;
constexpr int kMinColumnsForBoth = 80; // for the chat and the playlist side by side
constexpr int kInputRows = 3;          // with its border

volatile sig_atomic_t g_interrupted = 0; // Ctrl-C
volatile sig_atomic_t g_ended = 0;

void OnSignal(int signum)
{
    (signum == SIGINT ? g_interrupted : g_ended) = 1;
}

void HandleSignals()
{
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);
    std::signal(SIGHUP, OnSignal);
}

// A part of the screen with a border
struct Box
{
    int row = 0;
    int column = 0;
    int rows = 0; // 0 if it isn't shown
    int columns = 0;

    int innerRows() const { return std::max(0, rows - 2); }
    int innerColumns() const { return std::max(0, columns - 4); } // and a space at either side
    bool contains(int y, int x) const
    {
        return y >= row && y < row + rows && x >= column && x < column + columns;
    }
};

struct Layout
{
    Box chat;
    Box playlist;
    Box input;
    int status_row = 0;
    bool too_small = false;
};

// Where there is no room for both, only the chat or the playlist is shown
Layout ArrangeScreen(int rows, int columns, bool playlist_focused)
{
    Layout layout;
    layout.too_small = rows < kMinRows || columns < kMinColumns;
    if (layout.too_small)
    {
        return layout;
    }
    const int panel_rows = rows - kInputRows - 1;
    layout.input = {panel_rows, 0, kInputRows, columns};
    layout.status_row = rows - 1;
    if (columns >= kMinColumnsForBoth)
    {
        const int chat_columns = columns / 2;
        layout.chat = {0, 0, panel_rows, chat_columns};
        layout.playlist = {0, chat_columns, panel_rows, columns - chat_columns};
    }
    else
    {
        (playlist_focused ? layout.playlist : layout.chat) = {0, 0, panel_rows, columns};
    }
    return layout;
}

struct ChatRow
{
    std::string text;
    ChatMessage::From from = ChatMessage::From::Program;
};

std::vector<ChatRow> ChatRows(const std::vector<ChatMessage> &messages, int columns)
{
    std::vector<ChatRow> rows;
    for (const ChatMessage &message : messages)
    {
        const bool from_user = message.from == ChatMessage::From::User;
        if (from_user && !rows.empty())
        {
            rows.push_back({});
        }
        const std::string label = from_user                                    ? "> "
                                  : message.from == ChatMessage::From::Error   ? "Error: "
                                  : message.from == ChatMessage::From::Warning ? "Warning: "
                                                                               : "";
        for (std::string &line : WrapText(label + message.text, static_cast<size_t>(std::max(0, columns))))
        {
            rows.push_back({std::move(line), message.from});
        }
    }
    return rows;
}

// The screen, for as long as this object lives
class Screen
{
public:
    Screen()
    {
        notcurses_options options = {};
        options.flags = NCOPTION_SUPPRESS_BANNERS;
        context_ = notcurses_core_init(&options, nullptr);
        if (context_)
        {
            // notcurses has put its own handlers in place, which end the program at once
            HandleSignals();
            notcurses_mice_enable(context_, NCMICE_BUTTON_EVENT);
        }
    }
    ~Screen()
    {
        if (context_)
        {
            notcurses_stop(context_);
        }
    }
    Screen(const Screen &) = delete;
    Screen &operator=(const Screen &) = delete;

    struct notcurses *context() const { return context_; }

private:
    struct notcurses *context_ = nullptr;
};

class ChatScreen
{
public:
    ChatScreen(ChatSession &session, const std::optional<Theme> &theme) : session_(session), chosen_theme_(theme)
    {
        input_.remember(LoadChatHistory());
    }

    // Puts the chat on the screen, also after closing it. Returns false if it can't.
    bool open()
    {
        screen_ = std::make_unique<Screen>();
        context_ = screen_->context();
        if (!context_)
        {
            return false;
        }
        plane_ = notcurses_stdplane(context_);
        theme_ = chosen_theme_ ? *chosen_theme_ : ThemeFromTerminal(ReadTerminalColors(context_));
        uint64_t channels = 0;
        if (theme_.background)
        {
            ncchannels_set_bg_rgb(&channels, *theme_.background);
        }
        ncplane_set_base(plane_, " ", 0, channels);
        arrange();
        return true;
    }

    // Until the session ends. Returns false if the screen couldn't be opened again
    // after the player.
    bool run()
    {
        bool redraw = true;
        long shown_seconds = 0;
        while (!session_.finished() && !g_ended)
        {
            if (g_interrupted)
            {
                g_interrupted = 0;
                session_.busy() ? session_.cancel() : session_.quit();
            }
            if (const std::optional<std::string> file = session_.takeFileToPlay())
            {
                // Both can't use the terminal at once
                screen_.reset();
                HandleSignals(); // notcurses has put the ones from before it back
                const std::string problem = RunProgram("tui-player", {*file}, [] { return g_ended == 0; });
                g_interrupted = 0; // Ctrl-C was for the player
                if (g_ended)
                {
                    return true;
                }
                if (!open())
                {
                    return false;
                }
                if (!problem.empty())
                {
                    session_.reportPlayer(problem);
                }
                redraw = true;
            }
            if (session_.update())
            {
                chat_scroll_ = 0;
                redraw = true;
            }
            if (session_.playlistNumber() != playlist_number_)
            {
                playlist_number_ = session_.playlistNumber();
                position_ = {};
            }
            if (const long seconds = session_.busyFor().count(); seconds != shown_seconds)
            {
                shown_seconds = seconds;
                redraw = true;
            }
            if (redraw && !session_.finished())
            {
                draw();
                redraw = false;
            }
            for (KeyPress key = WaitForKey(context_, 100); key.id != 0 && !session_.finished(); key = NextKey(context_))
            {
                handleKey(key);
                redraw = true;
            }
        }
        return true;
    }

private:
    void arrange()
    {
        unsigned int rows = 0, columns = 0;
        ncplane_dim_yx(plane_, &rows, &columns);
        rows_ = static_cast<int>(rows);
        columns_ = static_cast<int>(columns);
        layout_ = ArrangeScreen(rows_, columns_, playlist_focused_);
    }

    void handleKey(const KeyPress &key)
    {
        if (key.id == NCKEY_RESIZE)
        {
            notcurses_refresh(context_, nullptr, nullptr);
            arrange();
            return;
        }
        if (nckey_mouse_p(key.id))
        {
            handleMouse(key);
            return;
        }
        // Pasted text comes faster than anyone types. A line break in it doesn't send
        // the message, as that could cost money before it is complete.
        const auto now = std::chrono::steady_clock::now();
        const bool is_enter = key.id == NCKEY_ENTER || key.id == '\n' || key.id == '\r';
        const bool pasted = is_enter && now - typed_at_ < std::chrono::milliseconds(5);
        if (pasted || !key.text.empty())
        {
            typed_at_ = now;
        }

        hint_.clear();
        const int page = std::max(1, layout_.chat.innerRows() - 1);
        if (key.id == NCKEY_TAB || key.id == '\t')
        {
            playlist_focused_ = !playlist_focused_;
            arrange();
        }
        else if (key.id == NCKEY_ESC && session_.busy())
        {
            session_.cancel();
            hint_ = "Canceling...";
        }
        else if (playlist_focused_)
        {
            handlePlaylistKey(key);
        }
        else if (pasted)
        {
            input_.type(" ");
        }
        else if (is_enter)
        {
            const bool is_answer = session_.isAnswer(input_.text()); // Not worth going back to
            if (session_.submit(input_.text()))
            {
                const std::string line = input_.take(!is_answer);
                if (!is_answer)
                {
                    SaveToChatHistory(line);
                }
                chat_scroll_ = 0;
            }
            else
            {
                hint_ = "Wait for the playlist, or press Esc to cancel it";
            }
        }
        else if (key.id == NCKEY_PGUP)
        {
            scrollChat(page);
        }
        else if (key.id == NCKEY_PGDOWN)
        {
            scrollChat(-page);
        }
        else
        {
            handleInputKey(key);
        }
    }

    void handleInputKey(const KeyPress &key)
    {
        switch (key.id)
        {
        case NCKEY_ESC:
            input_.clear();
            break;
        case NCKEY_BACKSPACE:
        case 0x08:
        case 0x7F:
            input_.eraseBefore();
            break;
        case NCKEY_DEL:
            input_.eraseAfter();
            break;
        case NCKEY_LEFT:
            input_.left();
            break;
        case NCKEY_RIGHT:
            input_.right();
            break;
        case NCKEY_HOME:
            input_.home();
            break;
        case NCKEY_END:
            input_.end();
            break;
        case NCKEY_UP:
            input_.earlier();
            break;
        case NCKEY_DOWN:
            input_.later();
            break;
        default:
            input_.type(SanitizeUtf8(key.text));
            break;
        }
    }

    void handlePlaylistKey(const KeyPress &key)
    {
        const long page = std::max(1, layout_.playlist.innerRows() - 1);
        const auto size = static_cast<long>(session_.playlist().size());
        if (editPlaylist(key))
        {
            return;
        }
        long tracks = 0;
        switch (key.id)
        {
        case NCKEY_ESC:
            playlist_focused_ = false;
            arrange();
            return;
        case NCKEY_UP:
            tracks = -1;
            break;
        case NCKEY_DOWN:
            tracks = 1;
            break;
        case NCKEY_PGUP:
            tracks = -page;
            break;
        case NCKEY_PGDOWN:
            tracks = page;
            break;
        case NCKEY_HOME:
            tracks = -size;
            break;
        case NCKEY_END:
            tracks = size;
            break;
        default:
            // By text, as terminals differ in what they send for Shift
            if (key.text != "j" && key.text != "k")
            {
                return;
            }
            tracks = key.text == "j" ? 1 : -1;
            break;
        }
        position_.cursor = MoveCursor(position_.cursor, tracks, session_.playlist().size());
    }

    // Returns whether the key was for editing
    bool editPlaylist(const KeyPress &key)
    {
        const size_t cursor = position_.cursor;
        const bool redo = key.ctrl && (key.id == 'r' || key.id == 'R');
        const bool is_edit = key.id == NCKEY_DEL || key.text == "d" || key.text == "p" || key.text == "J" || key.text == "K";
        if (redo || key.text == "u")
        {
            hint_ = redo ? session_.redo() : session_.undo();
        }
        else if (is_edit && session_.busy())
        {
            hint_ = "Wait for the playlist, or press Esc to cancel it";
        }
        else if (key.id == NCKEY_DEL || key.text == "d")
        {
            session_.remove(cursor);
        }
        else if (key.text == "p")
        {
            session_.togglePin(cursor);
        }
        else if (is_edit)
        {
            const int step = key.text == "J" ? 1 : -1;
            if (session_.move(cursor, step))
            {
                position_.cursor = MoveCursor(cursor, step, session_.playlist().size());
            }
        }
        else
        {
            return false;
        }
        // The playlist can be shorter now
        position_.cursor = MoveCursor(position_.cursor, 0, session_.playlist().size());
        return true;
    }

    void handleMouse(const KeyPress &key)
    {
        constexpr int kWheelRows = 3;
        const bool up = key.id == NCKEY_SCROLL_UP;
        const bool on_playlist = layout_.playlist.contains(key.row, key.column);
        if (up || key.id == NCKEY_SCROLL_DOWN)
        {
            if (on_playlist)
            {
                ScrollRows(position_, up ? -kWheelRows : kWheelRows, session_.playlist().size(),
                           layout_.playlist.innerRows());
            }
            else if (layout_.chat.contains(key.row, key.column))
            {
                scrollChat(up ? kWheelRows : -kWheelRows);
            }
        }
        else if (key.id == NCKEY_BUTTON1)
        {
            playlist_focused_ = on_playlist;
            const auto track = TrackOnRow(position_, key.row - layout_.playlist.row - 1, session_.playlist().size(),
                                          layout_.playlist.innerRows());
            if (on_playlist && track)
            {
                position_.cursor = *track;
            }
            arrange();
        }
    }

    // Up is positive, as 0 is the end of the chat
    void scrollChat(int rows)
    {
        const auto total = static_cast<int>(ChatRows(session_.messages(), layout_.chat.innerColumns()).size());
        chat_scroll_ = std::clamp(chat_scroll_ + rows, 0, std::max(0, total - layout_.chat.innerRows()));
    }

    void put(int row, int column, const std::string &text, Color color, bool bold = false)
    {
        ncplane_set_fg_rgb(plane_, color);
        ncplane_set_styles(plane_, bold ? NCSTYLE_BOLD : NCSTYLE_NONE);
        ncplane_putstr_yx(plane_, row, column, text.c_str());
        ncplane_set_styles(plane_, NCSTYLE_NONE);
    }

    void useBackground(std::optional<Color> color)
    {
        if (color)
        {
            ncplane_set_bg_rgb(plane_, *color);
        }
        else
        {
            ncplane_set_bg_default(plane_);
        }
    }

    // Shows the first of the footers that fits
    void drawBox(const Box &box, const std::string &title, std::initializer_list<const char *> footers, bool focused)
    {
        const Color color = focused ? theme_.accent : theme_.track;
        std::string line;
        for (int i = 0; i < box.columns - 2; ++i)
        {
            line += "─";
        }
        put(box.row, box.column, "┌" + line + "┐", color);
        for (int i = 1; i < box.rows - 1; ++i)
        {
            put(box.row + i, box.column, "│", color);
            put(box.row + i, box.column + box.columns - 1, "│", color);
        }
        put(box.row + box.rows - 1, box.column, "└" + line + "┘", color);
        const auto room = static_cast<size_t>(box.innerColumns() - 2);
        put(box.row, box.column + 2, " " + FitToColumns(title, room) + " ", focused ? theme_.accent : theme_.text, true);
        for (const std::string footer : footers)
        {
            if (!footer.empty() && DisplayWidth(footer) <= room)
            {
                put(box.row + box.rows - 1, box.column + 2, " " + footer + " ", theme_.muted);
                break;
            }
        }
    }

    void drawChat()
    {
        const Box &box = layout_.chat;
        drawBox(box, "vibe-playlist", {chat_scroll_ > 0 ? "more below: PgDn" : ""}, false);
        const std::vector<ChatRow> rows = ChatRows(session_.messages(), box.innerColumns());
        const int total = static_cast<int>(rows.size()), visible = box.innerRows();
        chat_scroll_ = std::clamp(chat_scroll_, 0, std::max(0, total - visible)); // After a resize
        const int first = std::max(0, total - visible - chat_scroll_);
        for (int i = first; i < std::min(total, first + visible); ++i)
        {
            const ChatRow &row = rows[static_cast<size_t>(i)];
            const bool from_user = row.from == ChatMessage::From::User;
            put(box.row + 1 + i - first, box.column + 2, row.text,
                from_user                                ? theme_.key
                : row.from == ChatMessage::From::Error   ? theme_.stopped
                : row.from == ChatMessage::From::Warning ? theme_.paused
                                                         : theme_.text,
                from_user);
        }
    }

    void drawPlaylist()
    {
        const Box &box = layout_.playlist;
        const std::vector<TrackMetadata> &tracks = session_.playlist();
        std::string title = "Playlist";
        if (!tracks.empty())
        {
            title += ": " + std::to_string(tracks.size()) + (tracks.size() == 1 ? " track, " : " tracks, ") +
                     DescribePlayingTime(PlayingTime(tracks)) + (session_.isSaved() ? "" : " (not saved)");
        }
        if (playlist_focused_)
        {
            drawBox(box, title,
                    {"d: remove  J/K: move  p: pin  u: undo  Ctrl-R: redo  Tab: back",
                     "d: remove  J/K: move  p: pin  u: undo  Tab: back", "d J K p u: edit  Tab: back"},
                    true);
        }
        else
        {
            drawBox(box, title, {}, false);
        }
        if (tracks.empty())
        {
            put(box.row + 1, box.column + 2, FitToColumns("Nothing here yet", static_cast<size_t>(box.innerColumns())),
                theme_.muted);
            return;
        }

        ScrollToCursor(position_, tracks.size(), box.innerRows());
        const size_t number_width = std::to_string(tracks.size()).size();
        for (int row = 0; row < box.innerRows(); ++row)
        {
            const auto index = TrackOnRow(position_, row, tracks.size(), box.innerRows());
            if (!index)
            {
                break;
            }
            const TrackMetadata &track = tracks[*index];
            std::string number = std::to_string(*index + 1);
            number.insert(0, number_width - number.size(), ' ');
            const int64_t seconds = std::max<int64_t>(0, track.duration_ms) / 1000;
            const std::string rest = std::to_string(seconds % 60);
            const std::string time =
                " " + std::to_string(seconds / 60) + (rest.size() < 2 ? ":0" : ":") + rest;
            const std::string name = (track.artist ? SafeText(*track.artist) + " - " : "") +
                                     SafeText(track.title ? *track.title : track.filename);
            const int room = box.innerColumns() - static_cast<int>(number.size() + 2 + time.size());

            const bool selected = playlist_focused_ && *index == position_.cursor;
            useBackground(selected ? std::optional(theme_.selection) : theme_.background);
            const int y = box.row + 1 + row;
            int x = box.column + 2;
            put(y, x, number + "  ", selected ? theme_.strong : theme_.muted);
            if (session_.isPinned(*index))
            {
                put(y, x + static_cast<int>(number.size()), "◆", theme_.playing);
            }
            x += static_cast<int>(number.size()) + 2;
            put(y, x, PadToColumns(name, static_cast<size_t>(std::max(0, room))),
                selected ? theme_.strong : theme_.text);
            put(y, x + std::max(0, room), time, selected ? theme_.strong : theme_.muted);
            useBackground(theme_.background);
        }
    }

    void drawInput()
    {
        const Box &box = layout_.input;
        const bool both = layout_.chat.rows > 0 && layout_.playlist.rows > 0;
        drawBox(box, "Your message",
                {both ? "Enter: send  Tab: go to the playlist  /help" : "Enter: send  Tab: playlist  /help",
                 "Enter: send  /help"},
                !playlist_focused_);
        const LineEditor::View view = input_.view(static_cast<size_t>(box.innerColumns()));
        put(box.row + 1, box.column + 2, view.text, theme_.strong);
        if (playlist_focused_)
        {
            notcurses_cursor_disable(context_);
        }
        else
        {
            notcurses_cursor_enable(context_, box.row + 1, box.column + 2 + static_cast<int>(view.cursor_column));
        }
    }

    void drawStatus()
    {
        std::string text = SafeText(session_.backendName());
        Color color = theme_.muted;
        if (!hint_.empty())
        {
            text = hint_;
            color = theme_.paused;
        }
        else if (session_.busy())
        {
            text = "Making a playlist... " + std::to_string(session_.busyFor().count()) + " s (Esc: cancel)";
            color = theme_.playing;
        }
        else if (const std::string rules = session_.rules(); !rules.empty())
        {
            text += " | " + rules;
        }

        // The cost always stays in view
        const std::string cost = session_.cost().empty() ? "free" : "Cost so far: " + session_.cost();
        const int cost_width = static_cast<int>(DisplayWidth(cost));
        put(layout_.status_row, columns_ - cost_width - 1, cost, theme_.violet);
        put(layout_.status_row, 1, FitToColumns(text, static_cast<size_t>(std::max(0, columns_ - cost_width - 4))), color);
    }

    void draw()
    {
        useBackground(theme_.background);
        ncplane_erase(plane_);
        if (layout_.too_small)
        {
            notcurses_cursor_disable(context_);
            put(0, 0, FitToColumns("Terminal too small", static_cast<size_t>(columns_)), theme_.stopped);
        }
        else
        {
            if (layout_.chat.rows > 0)
            {
                drawChat();
            }
            if (layout_.playlist.rows > 0)
            {
                drawPlaylist();
            }
            drawInput();
            drawStatus();
        }
        notcurses_render(context_);
    }

    ChatSession &session_;
    std::optional<Theme> chosen_theme_;
    Theme theme_;
    std::unique_ptr<Screen> screen_;
    struct notcurses *context_ = nullptr;
    struct ncplane *plane_ = nullptr;

    int rows_ = 0;
    int columns_ = 0;
    Layout layout_;
    LineEditor input_;
    std::chrono::steady_clock::time_point typed_at_;
    std::string hint_;    // instead of the usual status, until the next key
    int chat_scroll_ = 0; // rows up from the end
    bool playlist_focused_ = false;
    PlaylistPosition position_;
    uint64_t playlist_number_ = 0;
};
} // namespace

bool RunChatScreen(ChatSession &session, const std::optional<Theme> &theme)
{
    g_interrupted = 0;
    g_ended = 0;
    ChatScreen screen(session, theme);
    return screen.open() && screen.run();
}
