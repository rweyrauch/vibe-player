/*
 * vibe-player
 * list/src/chat_session.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "chat_session.h"
#include "playlist.h"
#include "text_util.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stop_token>
#include <system_error>
#include <utility>

#include <spdlog/spdlog.h>

namespace
{
constexpr const char *kHelp =
    "Type what to change, and the playlist follows. These commands do the rest:\n"
    "/new TEXT - make a new playlist instead of changing this one\n"
    "/tracks 20, /duration 1h30m - set the length\n"
    "/genre rock; jazz, /artist NAME, /year 1980s - only choose from these tracks\n"
    "/max-per-artist 2, /spread-artists - keep one artist from taking over\n"
    "/options - show what is set; off removes one, as in /tracks off\n"
    "/backend chatgpt best - switch to another AI, and model if you like\n"
    "/undo, /redo - take back the last change, or make it again\n"
    "/play - listen to the playlist in tui-player, and come back here after\n"
    "/save FILE - save the playlist as M3U, or as plain text if the name ends in .txt\n"
    "/quit - leave\n"
    "In the playlist, d removes a track, J and K move it down and up, p pins it so that it stays, "
    "and u and Ctrl-R undo and redo.\n"
    "Tab goes to the playlist and back, Page Up and Page Down scroll, Up and Down bring back what you "
    "typed before, also in earlier chats, and Esc cancels a request.";

constexpr const char *kHelpInPlayer =
    "\ntui-player has opened this chat, and the music plays on. /play goes back there with this playlist, saved or "
    "not. /quit goes back with the last one you saved here, or changes nothing if you saved none.";

std::string Trim(const std::string &text)
{
    constexpr const char *kSpace = " \t\r\n";
    const size_t begin = text.find_first_not_of(kSpace);
    return begin == std::string::npos ? "" : text.substr(begin, text.find_last_not_of(kSpace) - begin + 1);
}

std::string Lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// "~/a" as a file in the home folder, and a name without a known ending as an M3U file
std::string FileFor(const std::string &name)
{
    std::string file = name;
    const char *home = std::getenv("HOME");
    if (file.starts_with("~/") && home)
    {
        file = home + file.substr(1);
    }
    const bool is_text = Lower(file).ends_with(".txt");
    return is_text || FormatForFile(file) == PlaylistFormat::M3U ? file : file + ".m3u";
}

std::string AbsolutePath(const std::string &file)
{
    std::error_code ec;
    const std::filesystem::path path = std::filesystem::weakly_canonical(file, ec);
    return ec ? file : path.string();
}

// Collects what is written to std::cerr, which would end up all over the screen
class ErrorOutput
{
public:
    ErrorOutput() : before_(std::cerr.rdbuf(text_.rdbuf())) {}
    ~ErrorOutput() { std::cerr.rdbuf(before_); }
    ErrorOutput(const ErrorOutput &) = delete;
    ErrorOutput &operator=(const ErrorOutput &) = delete;

    std::string text() const { return Trim(text_.str()); }

private:
    std::ostringstream text_;
    std::streambuf *before_;
};

std::string Name(const TrackMetadata &track)
{
    return '"' + SafeText(track.title ? *track.title : track.filename) + '"';
}

std::string Join(const std::vector<std::string> &parts)
{
    std::string text;
    for (const std::string &part : parts)
    {
        text += (text.empty() ? "" : ", ") + part;
    }
    return text;
}

std::string Describe(const std::vector<TrackMetadata> &tracks)
{
    return std::to_string(tracks.size()) + (tracks.size() == 1 ? " track, " : " tracks, ") +
           DescribePlayingTime(PlayingTime(tracks));
}

// A model only sees the playlist and the last message, but that can be about an
// earlier one: "even slower"
std::string WithEarlierRequests(const std::string &text, const std::vector<std::string> &requests)
{
    constexpr size_t kMost = 10;
    if (requests.empty())
    {
        return text;
    }
    std::string result = text + "\n\nThe playlist already follows my earlier requests, the oldest first:";
    for (size_t i = requests.size() - std::min(kMost, requests.size()); i < requests.size(); ++i)
    {
        result += "\n- " + requests[i];
    }
    return result;
}
} // namespace

ChatSession::ChatSession(std::unique_ptr<AIBackend> backend, std::vector<TrackMetadata> library, ChatOptions options)
    : backend_(std::move(backend)), all_tracks_(std::move(library)), options_(std::move(options)),
      file_(options_.file), costs_money_(backend_->costsMoney())
{
    library_ = options_.rules.filter().apply(all_tracks_);
    now_.playlist = std::exchange(options_.playlist, {});
    now_.requests = std::exchange(options_.requests, {});
    const std::string count = std::to_string(library_.size()) + (library_.size() == 1 ? " track" : " tracks");
    std::string welcome;
    if (!backend_->canRefine())
    {
        welcome = "Type words to look for in " + count + ", such as an artist, a genre or a decade. "
                  "This backend goes by words only, so each message makes a new playlist.";
    }
    else if (now_.playlist.empty())
    {
        welcome = "What would you like to hear? There are " + count + " to choose from. "
                  "After that, say what to change, such as \"slower\" or \"more from the 80s\".";
    }
    else
    {
        welcome = "This is your playlist. Say what to change, such as \"slower\" or \"more from the 80s\".";
    }
    if (!options_.file_for_player.empty())
    {
        welcome += " /play goes back to the player with it.";
    }
    say(ChatMessage::From::Program, welcome + " /help shows the commands.");
}

void ChatSession::say(ChatMessage::From from, const std::string &text)
{
    messages_.push_back({from, text});
    changed_ = true;
}

bool ChatSession::isAnswer(const std::string &line) const
{
    const std::string answer = Lower(Trim(line));
    return question_ != Question::None && (answer == "y" || answer == "yes" || answer == "n" || answer == "no");
}

bool ChatSession::submit(const std::string &line)
{
    const std::string text = Trim(line);
    if (text.empty())
    {
        return true;
    }

    const bool is_answer = isAnswer(text);
    const Question question = std::exchange(question_, Question::None);
    if (is_answer)
    {
        say(ChatMessage::From::User, SafeText(text));
        const bool yes = Lower(text).starts_with('y');
        if (yes && question == Question::Quit)
        {
            finish();
        }
        else if (yes)
        {
            writeFile(question_file_);
        }
        else
        {
            say(ChatMessage::From::Program, question == Question::Quit ? "Carry on, then." : "Not saved.");
        }
        return true;
    }

    if (text.starts_with('/'))
    {
        // The others change what the backend is working with
        const std::string name = Lower(text.substr(0, text.find(' ')));
        const std::set<std::string> any_time = {"/help", "/save", "/play", "/options", "/quit", "/exit"};
        if (busy() && !any_time.contains(name))
        {
            return false;
        }
        say(ChatMessage::From::User, SafeText(text));
        command(text);
        return true;
    }

    if (busy())
    {
        return false;
    }
    say(ChatMessage::From::User, SafeText(text));
    ask(text, true);
    return true;
}

void ChatSession::command(const std::string &line)
{
    const size_t space = line.find(' ');
    const std::string name = Lower(line.substr(0, space));
    const std::string argument = space == std::string::npos ? "" : Trim(line.substr(space));
    if (name == "/help")
    {
        say(ChatMessage::From::Program, std::string(kHelp) + (options_.file_for_player.empty() ? "" : kHelpInPlayer));
    }
    else if (name == "/save")
    {
        save(argument);
    }
    else if (name == "/quit" || name == "/exit")
    {
        quit();
    }
    else if (name == "/play")
    {
        play();
    }
    else if (name == "/undo" || name == "/redo")
    {
        say(ChatMessage::From::Program, name == "/undo" ? undo() : redo());
    }
    else if (name == "/options")
    {
        showOptions();
    }
    else if (name == "/backend")
    {
        switchBackend(argument);
    }
    else if (name.size() > 1 && ChatRules::exists(name.substr(1)))
    {
        setRule(name.substr(1), argument);
    }
    else if (name == "/new" && !argument.empty())
    {
        ask(argument, false);
    }
    else if (name == "/new")
    {
        say(ChatMessage::From::Error, "Say what the new playlist should be, such as: /new quiet jazz");
    }
    else
    {
        say(ChatMessage::From::Error, "There is no command " + SafeText(name) + ". /help shows them all.");
    }
}

void ChatSession::ask(const std::string &text, bool keep_edits)
{
    PlaylistRequest request;
    request.length = options_.rules.length;
    request.variety = options_.rules.variety;
    request.shuffle = options_.shuffle;
    request.verbose = options_.verbose;
    request.reasons = true; // It isn't known yet whether the playlist will be saved
    keep_edits_ = keep_edits;

    std::vector<TrackMetadata> choices = library_;
    std::vector<TrackMetadata> current;
    if (keep_edits)
    {
        std::erase_if(choices, [this](const TrackMetadata &track) { return now_.removed.contains(track.filepath); });
        // The rules can have changed since these were chosen
        const TagFilter filter = options_.rules.filter();
        for (const TrackMetadata &track : now_.playlist)
        {
            const bool pinned = now_.pinned.contains(track.filepath);
            if (pinned)
            {
                request.pinned.push_back(track);
            }
            if (pinned || filter.accepts(track))
            {
                current.push_back(track);
            }
        }
        if (const size_t left_out = now_.playlist.size() - current.size(); left_out > 0 && backend_->canRefine())
        {
            say(ChatMessage::From::Program, "Leaving out " + std::to_string(left_out) +
                                                (left_out == 1 ? " track" : " tracks") + " that the filters don't match");
        }
    }
    const bool refine = !current.empty() && backend_->canRefine();

    // The requests to the APIs are JSON, which has to be valid UTF-8
    asked_ = SanitizeUtf8(text);
    refining_ = refine;
    request.prompt = refine ? WithEarlierRequests(asked_, now_.requests) : asked_;
    if (refine)
    {
        request.refine = std::move(current);
        request.shuffle = false; // Only what was asked for should change
    }

    done_ = false;
    result_.reset();
    asked_at_ = std::chrono::steady_clock::now();
    worker_ = std::jthread(
        [this, choices = std::move(choices), request = std::move(request)](const std::stop_token &stop)
        {
            const Reporter reporter(
                [this](MessageKind kind, const std::string &message)
                {
                    const std::lock_guard<std::mutex> lock(mutex_);
                    news_.push_back({kind == MessageKind::Error     ? ChatMessage::From::Error
                                     : kind == MessageKind::Warning ? ChatMessage::From::Warning
                                                                    : ChatMessage::From::Program,
                                     message});
                });
            std::optional<std::vector<TrackMetadata>> tracks;
            try
            {
                tracks = MakePlaylist(backend_.get(), choices, request, reporter, stop);
            }
            catch (const std::exception &e)
            {
                spdlog::error("Making a playlist failed: {}", e.what());
                reporter.error(SafeText(e.what()));
            }
            const std::lock_guard<std::mutex> lock(mutex_);
            result_ = std::move(tracks);
            done_ = true;
        });
    changed_ = true;
}

bool ChatSession::update()
{
    bool done = false;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        for (const ChatMessage &message : news_)
        {
            say(message.from, message.text);
        }
        news_.clear();
        done = std::exchange(done_, false);
    }
    if (done)
    {
        const bool canceled = worker_.get_stop_source().stop_requested();
        worker_.join();
        spending_ = backend_->spending();
        if (canceled)
        {
            say(ChatMessage::From::Program,
                backend_->costsMoney() ? "Canceled. The request may still cost something." : "Canceled.");
        }
        else if (result_)
        {
            Version next;
            if (keep_edits_)
            {
                next.pinned = now_.pinned;
                next.removed = now_.removed;
            }
            if (refining_)
            {
                next.requests = now_.requests;
            }
            next.requests.push_back(asked_);
            next.playlist = std::move(*result_);
            next.content = ++last_content_;
            next.change = '"' + SafeText(asked_) + '"';
            changeTo(std::move(next));
            ++playlist_number_;
            // With a length, MakePlaylist has just said this
            if (options_.rules.length.empty())
            {
                say(ChatMessage::From::Program,
                    (refining_ ? "Changed the playlist: " : "Made a playlist: ") + Describe(now_.playlist) + ".");
            }
        }
        result_.reset();
    }
    return std::exchange(changed_, false);
}

std::chrono::seconds ChatSession::busyFor() const
{
    return busy() ? std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - asked_at_)
                  : std::chrono::seconds(0);
}

void ChatSession::cancel()
{
    worker_.request_stop();
}

void ChatSession::finish()
{
    finished_ = true;
    cancel(); // Or leaving would wait for the backend
}

void ChatSession::quit()
{
    if (isSaved() || question_ == Question::Quit)
    {
        finish();
        return;
    }
    question_ = Question::Quit;
    say(ChatMessage::From::Warning, "The playlist isn't saved. Quit anyway? (yes or no)");
}

void ChatSession::save(const std::string &name)
{
    if (now_.playlist.empty())
    {
        say(ChatMessage::From::Error, "There is no playlist to save yet.");
        return;
    }
    if (name.empty() && file_.empty())
    {
        say(ChatMessage::From::Error, "Give the file a name, such as: /save party.m3u");
        return;
    }
    // "music/" would become the hidden file "music/.m3u"
    if (const std::filesystem::path last = std::filesystem::path(name).filename();
        !name.empty() && (last.empty() || last == "." || last == ".."))
    {
        say(ChatMessage::From::Error, SafeText(name) + " is a folder. Add a name for the file, such as: /save " +
                                          SafeText(name) + (last.empty() ? "" : "/") + "party.m3u");
        return;
    }
    const std::string file = name.empty() ? file_ : FileFor(name);
    std::error_code ec;
    if (std::filesystem::exists(file, ec) && !written_.contains(AbsolutePath(file)))
    {
        question_ = Question::Replace;
        question_file_ = file;
        say(ChatMessage::From::Warning, SafeText(file) + " already exists. Replace it? (yes or no)");
        return;
    }
    writeFile(file);
}

bool ChatSession::writePlaylist(const std::string &file, bool relative_paths)
{
    const ErrorOutput errors;
    Playlist playlist = Playlist::fromTracks(now_.playlist);
    playlist.setPrompts(now_.requests);
    const bool written = playlist.saveToFile(file, FormatForFile(file), relative_paths);
    if (std::string text = errors.text(); !text.empty())
    {
        // The chat says itself what kind of message it is
        for (const std::string prefix : {"Error: ", "Warning: "})
        {
            text = text.starts_with(prefix) ? text.substr(prefix.size()) : text;
        }
        say(written ? ChatMessage::From::Warning : ChatMessage::From::Error, text);
    }
    return written;
}

void ChatSession::writeFile(const std::string &file)
{
    if (writePlaylist(file, options_.relative_paths))
    {
        file_ = file;
        saved_file_ = file;
        saved_content_ = now_.content;
        written_.insert(AbsolutePath(file));
        say(ChatMessage::From::Program, "Saved as " + SafeText(file) + ".");
    }
}

std::optional<std::string> ChatSession::fileForPlayer() const
{
    if (file_to_play_ || saved_file_.empty())
    {
        return file_to_play_;
    }
    return AbsolutePath(saved_file_);
}

void ChatSession::play()
{
    if (now_.playlist.empty())
    {
        say(ChatMessage::From::Error, "There is no playlist to play yet.");
        return;
    }
    const bool for_player = !options_.file_for_player.empty();
    // The player remembers its place by the file, so give it the user's own if possible
    if (!saved_file_.empty() && now_.content == saved_content_)
    {
        file_to_play_ = AbsolutePath(saved_file_);
        if (for_player)
        {
            finish();
        }
        return;
    }
    if (for_player)
    {
        if (writePlaylist(options_.file_for_player, /*relative_paths=*/false))
        {
            file_to_play_ = options_.file_for_player;
            finish();
        }
        return;
    }
    const char *home = std::getenv("HOME");
    const std::filesystem::path folder = std::filesystem::path(home ? home : ".") / ".cache" / "vibe-playlist";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec); // If this fails, so does writing
    const std::string file = (folder / "chat.m3u").string();
    if (writePlaylist(file, /*relative_paths=*/false))
    {
        file_to_play_ = file;
    }
}

void ChatSession::changeTo(Version next)
{
    constexpr size_t kMostVersions = 100;
    undo_.push_back(std::exchange(now_, std::move(next)));
    if (undo_.size() > kMostVersions)
    {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
    moved_.clear();
    changed_ = true;
}

bool ChatSession::remove(size_t index)
{
    if (busy() || index >= now_.playlist.size())
    {
        return false;
    }
    Version next = now_;
    const TrackMetadata &track = now_.playlist[index];
    next.pinned.erase(track.filepath);
    next.removed.insert(track.filepath);
    next.playlist.erase(next.playlist.begin() + static_cast<std::ptrdiff_t>(index));
    next.content = ++last_content_;
    next.change = "removing " + Name(track);
    changeTo(std::move(next));
    return true;
}

bool ChatSession::move(size_t index, int places)
{
    const auto target = static_cast<int64_t>(index) + places;
    if (busy() || index >= now_.playlist.size() || places == 0 || target < 0 ||
        target >= static_cast<int64_t>(now_.playlist.size()))
    {
        return false;
    }
    Version next = now_;
    const TrackMetadata track = now_.playlist[index];
    next.playlist.erase(next.playlist.begin() + static_cast<std::ptrdiff_t>(index));
    next.playlist.insert(next.playlist.begin() + static_cast<std::ptrdiff_t>(target), track);
    next.content = ++last_content_;
    next.change = "moving " + Name(track);
    if (moved_ == track.filepath && now_.content != saved_content_)
    {
        // One change, however many steps it takes
        now_ = std::move(next);
        changed_ = true;
        return true;
    }
    changeTo(std::move(next));
    moved_ = track.filepath;
    return true;
}

bool ChatSession::togglePin(size_t index)
{
    if (busy() || index >= now_.playlist.size())
    {
        return false;
    }
    Version next = now_;
    const TrackMetadata &track = now_.playlist[index];
    const bool was_pinned = next.pinned.erase(track.filepath) > 0;
    if (!was_pinned)
    {
        next.pinned.insert(track.filepath);
    }
    next.change = (was_pinned ? "unpinning " : "pinning ") + Name(track);
    changeTo(std::move(next));
    return true;
}

bool ChatSession::isPinned(size_t index) const
{
    return index < now_.playlist.size() && now_.pinned.contains(now_.playlist[index].filepath);
}

std::string ChatSession::undo()
{
    if (busy() || undo_.empty())
    {
        return busy() ? "Not while a playlist is being made" : "There is nothing to undo";
    }
    const std::string change = now_.change;
    redo_.push_back(std::exchange(now_, std::move(undo_.back())));
    undo_.pop_back();
    moved_.clear();
    changed_ = true;
    return "Undid " + change;
}

std::string ChatSession::redo()
{
    if (busy() || redo_.empty())
    {
        return busy() ? "Not while a playlist is being made" : "There is nothing to redo";
    }
    undo_.push_back(std::exchange(now_, std::move(redo_.back())));
    redo_.pop_back();
    moved_.clear();
    changed_ = true;
    return "Redid " + now_.change;
}

void ChatSession::setRule(const std::string &name, const std::string &value)
{
    ChatRules rules = options_.rules;
    std::string problem;
    if (!rules.set(name, SanitizeUtf8(value), problem))
    {
        say(ChatMessage::From::Error, problem);
        return;
    }
    std::string result = "From your next message on: " + (rules.describe().empty() ? "no rules" : Join(rules.describe()));
    if (name == "genre" || name == "artist" || name == "year")
    {
        std::vector<TrackMetadata> matching = rules.filter().apply(all_tracks_);
        if (matching.empty())
        {
            say(ChatMessage::From::Error, "No tracks in the library match that, so nothing has changed.");
            return;
        }
        library_ = std::move(matching);
        result += ". There are " + std::to_string(library_.size()) + " of " + std::to_string(all_tracks_.size()) +
                  " tracks to choose from";
    }
    options_.rules = std::move(rules);
    say(ChatMessage::From::Program, result + ".");
}

void ChatSession::switchBackend(const std::string &argument)
{
    const size_t space = argument.find(' ');
    BackendOptions wanted = options_.backend;
    wanted.type = Lower(argument.substr(0, space));
    if (wanted.type.empty())
    {
        say(ChatMessage::From::Error, "Say which one: claude, chatgpt, llamacpp or keyword");
        return;
    }
    if (space != std::string::npos)
    {
        const std::string model = SanitizeUtf8(Trim(argument.substr(space)));
        (wanted.type == "claude"    ? wanted.claude_model
         : wanted.type == "chatgpt" ? wanted.chatgpt_model
                                    : wanted.llama_model_path) = model;
    }
    const Reporter reporter(
        [this](MessageKind kind, const std::string &message)
        {
            say(kind == MessageKind::Error ? ChatMessage::From::Error : ChatMessage::From::Warning, message);
        });
    std::unique_ptr<AIBackend> backend = options_.create_backend(wanted, reporter);
    if (!backend)
    {
        return;
    }
    spent_before_.add(spending_);
    spending_ = {};
    backend_ = std::move(backend);
    costs_money_ = costs_money_ || backend_->costsMoney();
    options_.backend = std::move(wanted);
    say(ChatMessage::From::Program,
        "From your next message on: " + SafeText(backend_->name()) +
            (backend_->canRefine() ? "." : ". It goes by words only, so each message makes a new playlist."));
}

void ChatSession::showOptions()
{
    const std::string rules = Join(options_.rules.describe());
    say(ChatMessage::From::Program, "Backend: " + SafeText(backend_->name()) +
                                        "\nRules: " + (rules.empty() ? "none" : rules) + "\nTracks to choose from: " +
                                        std::to_string(library_.size()) + " of " + std::to_string(all_tracks_.size()));
}

std::string ChatSession::rules() const
{
    return Join(options_.rules.describe());
}

std::string ChatSession::cost() const
{
    if (!costs_money_)
    {
        return "";
    }
    Spending total = spent_before_;
    total.add(spending_);
    return total.describe();
}
