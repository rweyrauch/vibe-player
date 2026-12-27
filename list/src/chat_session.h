/*
 * vibe-player
 * list/src/chat_session.h
 *
 * A playlist that is made in a conversation: each message makes a new playlist or
 * changes the current one, in a thread of its own. Knows nothing about the screen.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef CHAT_SESSION_H
#define CHAT_SESSION_H

#include "ai_backend.h"
#include "chat_rules.h"
#include "metadata.h"
#include "playlist_maker.h"
#include "reporter.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

struct ChatMessage
{
    enum class From
    {
        User,
        Program,
        Warning,
        Error
    };
    From from = From::Program;
    std::string text; // Safe to print, except for line breaks
};

// What to start with
struct ChatOptions
{
    ChatRules rules;
    bool shuffle = false; // New playlists
    bool verbose = false;
    BackendOptions backend; // What the backend was made from, for /backend
    // Makes another one
    std::function<std::unique_ptr<AIBackend>(const BackendOptions &, const Reporter &)> create_backend = CreateBackend;
    std::vector<TrackMetadata> playlist; // To change; empty to start with nothing
    std::vector<std::string> requests;   // What that was made from; must be valid UTF-8
    std::string file;                    // For /save without a name; may be empty
    bool relative_paths = false;         // In saved files
    // Where to write an unsaved playlist for the player that has started this chat. /play
    // then goes back to that. Empty if none has.
    std::string file_for_player;
};

// To be used from one thread. Only update() brings in what the other one did, so
// nothing changes between two calls to it.
class ChatSession
{
public:
    // The library has every track, also those that the rules don't allow
    ChatSession(std::unique_ptr<AIBackend> backend, std::vector<TrackMetadata> library, ChatOptions options);

    // Handles a line from the user: a command that starts with "/", an answer to a
    // question, or a message for the backend. Returns false if that has to wait
    // until the backend is done.
    bool submit(const std::string &line);
    // Whether a line would be a yes or no to a question that was just asked
    bool isAnswer(const std::string &line) const;

    // Returns whether anything has changed since the last call
    bool update();

    bool busy() const { return worker_.joinable(); }
    std::chrono::seconds busyFor() const;
    // Has the backend stop. It is busy until it has.
    void cancel();

    // Asks first if the playlist isn't saved, unless it has just asked that
    void quit();
    bool finished() const { return finished_; }

    const std::vector<ChatMessage> &messages() const { return messages_; }
    const std::vector<TrackMetadata> &playlist() const { return now_.playlist; }
    // Goes up whenever the backend has made or changed the playlist
    uint64_t playlistNumber() const { return playlist_number_; }
    bool isSaved() const { return now_.content == saved_content_ || now_.playlist.empty(); }

    // Editing by hand. These do nothing and return false while the backend is busy, as
    // its playlist will replace this one, or if there is no such track.
    bool remove(size_t index); // The backend can't choose it again, until a new playlist
    bool move(size_t index, int places);
    bool togglePin(size_t index); // Pinned tracks stay when the backend changes the playlist
    bool isPinned(size_t index) const;

    // Take back the last change, by hand or by the backend, or make it again. Return what
    // to tell the user.
    std::string undo();
    std::string redo();

    // The playlist file to open in the player, once after /play
    std::optional<std::string> takeFileToPlay() { return std::exchange(file_to_play_, std::nullopt); }
    // The playlist file to go on with in the player that has started this chat, once it
    // is finished: that of /play, or else the last one saved
    std::optional<std::string> fileForPlayer() const;
    // What went wrong with /play; must be safe to print
    void reportPlayer(const std::string &problem) { say(ChatMessage::From::Error, problem); }

    std::string backendName() const { return backend_->name(); }
    // The length, variety and filters asked for; empty without any
    std::string rules() const;
    // What it has cost so far, such as "about $0.0123"; empty if it is free
    std::string cost() const;

private:
    enum class Question
    {
        None,
        Replace, // the file question_file_
        Quit
    };

    // The playlist at some point, for undoing
    struct Version
    {
        std::vector<TrackMetadata> playlist;
        std::set<std::string> pinned;      // paths
        std::set<std::string> removed;     // by hand
        std::vector<std::string> requests; // that led to it
        uint64_t content = 0;              // the same number for the same tracks in the same order
        std::string change;                // what made it, for the user
    };

    // Goes on with this version, and remembers the current one
    void changeTo(Version next);
    void setRule(const std::string &name, const std::string &value);
    void switchBackend(const std::string &argument);
    void showOptions();
    void play();
    // Returns whether it was written, and reports problems
    bool writePlaylist(const std::string &file, bool relative_paths);

    void say(ChatMessage::From from, const std::string &text);
    void command(const std::string &line);
    // Without keep_edits, a playlist that has nothing to do with the current one
    void ask(const std::string &text, bool keep_edits);
    void save(const std::string &name);
    void writeFile(const std::string &file);
    void finish();

    std::unique_ptr<AIBackend> backend_;
    std::vector<TrackMetadata> all_tracks_;
    std::vector<TrackMetadata> library_; // those that the rules allow
    ChatOptions options_;                // without the playlist
    std::string file_;

    std::vector<ChatMessage> messages_;
    Version now_;
    std::vector<Version> undo_; // the last one is the version before
    std::vector<Version> redo_;
    uint64_t last_content_ = 0;
    uint64_t saved_content_ = 0;
    std::string saved_file_; // with that content; empty if there is none
    std::string moved_;      // the path of the track that made this version by moving
    uint64_t playlist_number_ = 0;
    std::optional<std::string> file_to_play_;
    std::set<std::string> written_;     // files made here, which can be replaced
    std::string question_file_;

    // What the backend is working on
    std::string asked_;
    std::chrono::steady_clock::time_point asked_at_;
    Spending spending_;       // of this backend: a copy, as it changes its own while it works
    Spending spent_before_;   // by those before it

    // Together, as the class would have gaps otherwise
    Question question_ = Question::None;
    bool changed_ = true;
    bool finished_ = false;
    bool refining_ = false;    // what the backend is working on
    bool keep_edits_ = false;  // in that: the pinned and removed tracks
    bool costs_money_ = false; // this backend, or one before it

    // What the worker shares with the rest
    std::mutex mutex_;
    std::vector<ChatMessage> news_;
    std::optional<std::vector<TrackMetadata>> result_;
    bool done_ = false;

    std::jthread worker_; // Last, so that it has ended before the rest goes away
};

#endif // CHAT_SESSION_H
