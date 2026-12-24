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
#include "metadata.h"
#include "playlist_maker.h"
#include "reporter.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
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
    PlaylistRequest rules;               // Only the length, variety, shuffle and verbose
    std::vector<TrackMetadata> playlist; // To change; empty to start with nothing
    std::string file;                    // For /save without a name; may be empty
};

// To be used from one thread. Only update() brings in what the other one did, so
// nothing changes between two calls to it.
class ChatSession
{
public:
    ChatSession(std::unique_ptr<AIBackend> backend, std::vector<TrackMetadata> library, ChatOptions options);

    // Handles a line from the user: a command that starts with "/", an answer to a
    // question, or a message for the backend. Returns false if that has to wait
    // until the backend is done.
    bool submit(const std::string &line);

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
    const std::vector<TrackMetadata> &playlist() const { return playlist_; }
    // Goes up whenever there is another playlist
    uint64_t playlistNumber() const { return playlist_number_; }
    bool isSaved() const { return saved_ || playlist_.empty(); }

    std::string backendName() const { return backend_->name(); }
    // The length and variety asked for; empty without any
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

    void say(ChatMessage::From from, const std::string &text);
    void command(const std::string &line);
    void ask(const std::string &text, bool refine);
    void save(const std::string &name);
    void writeFile(const std::string &file);
    void finish();

    std::unique_ptr<AIBackend> backend_;
    std::vector<TrackMetadata> library_;
    PlaylistRequest rules_;
    std::string file_;

    std::vector<ChatMessage> messages_;
    std::vector<TrackMetadata> playlist_;
    uint64_t playlist_number_ = 0;
    bool saved_ = true;
    bool changed_ = true;
    bool finished_ = false;
    std::vector<std::string> requests_; // that led to the playlist
    std::set<std::string> written_;     // files made here, which can be replaced
    Question question_ = Question::None;
    std::string question_file_;

    // What the backend is working on
    std::string asked_;
    bool refining_ = false;
    std::chrono::steady_clock::time_point asked_at_;
    Spending spending_; // a copy, as the backend changes its own while it works

    // What the worker shares with the rest
    std::mutex mutex_;
    std::vector<ChatMessage> news_;
    bool done_ = false;
    std::optional<std::vector<TrackMetadata>> result_;

    std::jthread worker_; // Last, so that it has ended before the rest goes away
};

#endif // CHAT_SESSION_H
