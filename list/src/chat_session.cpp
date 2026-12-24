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
    "/save FILE - save the playlist as M3U, or as plain text if the name ends in .txt\n"
    "/quit - leave\n"
    "Tab goes to the playlist and back, Page Up and Page Down scroll, Up and Down bring back what you "
    "typed before, and Esc cancels a request.";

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
    : backend_(std::move(backend)), library_(std::move(library)), rules_(std::move(options.rules)),
      file_(std::move(options.file)), playlist_(std::move(options.playlist))
{
    const std::string count = std::to_string(library_.size()) + (library_.size() == 1 ? " track" : " tracks");
    std::string welcome;
    if (!backend_->canRefine())
    {
        welcome = "Type words to look for in " + count + ", such as an artist, a genre or a decade. "
                  "This backend goes by words only, so each message makes a new playlist.";
    }
    else if (playlist_.empty())
    {
        welcome = "What would you like to hear? There are " + count + " to choose from. "
                  "After that, say what to change, such as \"slower\" or \"more from the 80s\".";
    }
    else
    {
        welcome = "This is your playlist. Say what to change, such as \"slower\" or \"more from the 80s\".";
    }
    say(ChatMessage::From::Program, welcome + " /help shows the commands.");
}

void ChatSession::say(ChatMessage::From from, const std::string &text)
{
    messages_.push_back({from, text});
    changed_ = true;
}

bool ChatSession::submit(const std::string &line)
{
    const std::string text = Trim(line);
    if (text.empty())
    {
        return true;
    }

    const Question question = std::exchange(question_, Question::None);
    if (question != Question::None)
    {
        const std::string answer = Lower(text);
        const bool yes = answer == "y" || answer == "yes";
        if (yes || answer == "n" || answer == "no")
        {
            say(ChatMessage::From::User, SafeText(text));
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
        // Anything else is not an answer
    }

    if (text.starts_with('/'))
    {
        const size_t space = text.find(' ');
        const std::string name = Lower(text.substr(0, space));
        if (name == "/new" && space != std::string::npos)
        {
            if (busy())
            {
                return false;
            }
            say(ChatMessage::From::User, SafeText(text));
            ask(Trim(text.substr(space)), false);
            return true;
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
    ask(text, !playlist_.empty() && backend_->canRefine());
    return true;
}

void ChatSession::command(const std::string &line)
{
    const size_t space = line.find(' ');
    const std::string name = Lower(line.substr(0, space));
    const std::string argument = space == std::string::npos ? "" : Trim(line.substr(space));
    if (name == "/help")
    {
        say(ChatMessage::From::Program, kHelp);
    }
    else if (name == "/save")
    {
        save(argument);
    }
    else if (name == "/quit" || name == "/exit")
    {
        quit();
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

void ChatSession::ask(const std::string &text, bool refine)
{
    PlaylistRequest request = rules_;
    // The requests to the APIs are JSON, which has to be valid UTF-8
    asked_ = SanitizeUtf8(text);
    refining_ = refine;
    request.prompt = refine ? WithEarlierRequests(asked_, requests_) : asked_;
    if (refine)
    {
        request.refine = playlist_;
        request.shuffle = false; // Only what was asked for should change
    }

    done_ = false;
    result_.reset();
    asked_at_ = std::chrono::steady_clock::now();
    worker_ = std::jthread(
        [this, request = std::move(request)](const std::stop_token &stop)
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
                tracks = MakePlaylist(backend_.get(), library_, request, reporter, stop);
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
            playlist_ = std::move(*result_);
            ++playlist_number_;
            saved_ = false;
            if (!refining_)
            {
                requests_.clear();
            }
            requests_.push_back(asked_);
            // With a length, MakePlaylist has just said this
            if (rules_.length.empty())
            {
                say(ChatMessage::From::Program,
                    (refining_ ? "Changed the playlist: " : "Made a playlist: ") + Describe(playlist_) + ".");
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
    if (playlist_.empty())
    {
        say(ChatMessage::From::Error, "There is no playlist to save yet.");
        return;
    }
    if (name.empty() && file_.empty())
    {
        say(ChatMessage::From::Error, "Give the file a name, such as: /save party.m3u");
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

void ChatSession::writeFile(const std::string &file)
{
    const ErrorOutput errors;
    const bool written = Playlist::fromTracks(playlist_).saveToFile(file, FormatForFile(file));
    if (std::string text = errors.text(); !text.empty())
    {
        // The chat says itself what kind of message it is
        for (const std::string prefix : {"Error: ", "Warning: "})
        {
            text = text.starts_with(prefix) ? text.substr(prefix.size()) : text;
        }
        say(written ? ChatMessage::From::Warning : ChatMessage::From::Error, text);
    }
    if (written)
    {
        file_ = file;
        saved_ = true;
        written_.insert(AbsolutePath(file));
        say(ChatMessage::From::Program, "Saved as " + SafeText(file) + ".");
    }
}

std::string ChatSession::rules() const
{
    std::vector<std::string> parts;
    if (rules_.length.tracks > 0)
    {
        parts.push_back(std::to_string(rules_.length.tracks) + (rules_.length.tracks == 1 ? " track" : " tracks"));
    }
    if (rules_.length.duration_ms > 0)
    {
        parts.push_back(DescribePlayingTime(rules_.length.duration_ms));
    }
    if (rules_.variety.max_per_artist > 0)
    {
        parts.push_back("at most " + std::to_string(rules_.variety.max_per_artist) + " per artist");
    }
    if (rules_.variety.spread_artists)
    {
        parts.emplace_back("artists apart");
    }
    std::string text;
    for (const std::string &part : parts)
    {
        text += (text.empty() ? "" : ", ") + part;
    }
    return text;
}

std::string ChatSession::cost() const
{
    return backend_->costsMoney() ? spending_.describe() : "";
}
