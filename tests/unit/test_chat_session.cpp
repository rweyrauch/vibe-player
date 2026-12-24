/*
 * vibe-player
 * tests/unit/test_chat_session.cpp
 *
 * The conversation of vibe-playlist --tui: making and changing playlists, canceling,
 * saving and leaving.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_keyword.h"
#include "chat_session.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using Strings = std::vector<std::string>;

std::vector<TrackMetadata> Library()
{
    std::vector<TrackMetadata> library(6);
    for (size_t i = 0; i < library.size(); ++i)
    {
        library[i].title = "T" + std::to_string(i);
        library[i].artist = "Artist " + std::to_string(i);
        library[i].filename = *library[i].title + ".mp3";
        library[i].filepath = "/lib/" + library[i].filename;
        library[i].duration_ms = 60'000;
    }
    return library;
}

// What the backend is asked, and what it answers
struct Script
{
    std::vector<std::optional<Strings>> answers; // the last one again after that
    bool wait_for_stop = false;
    bool fail = false;
    // Only to be read while the session isn't busy
    Strings prompts;
    std::vector<std::vector<size_t>> current;
};

class ScriptedBackend : public AIBackend
{
public:
    explicit ScriptedBackend(std::shared_ptr<Script> script) : script_(std::move(script)) {}

    std::optional<Strings> generate(const std::string &prompt, const std::vector<TrackMetadata> & /*library*/,
                                    StreamCallback /*callback*/, bool /*verbose*/, const TrackMetadata * /*like*/) override
    {
        script_->prompts.push_back(prompt);
        script_->current.push_back(current_);
        while (script_->wait_for_stop && !stop_.stop_requested())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        UsageMeter meter("claude-haiku-5-5");
        meter.add({1'000'000 / 10, 0, 0, 0});
        spending_.add(meter);
        if (script_->fail)
        {
            throw std::runtime_error("out of tape");
        }
        return script_->answers[std::min(script_->prompts.size(), script_->answers.size()) - 1];
    }
    bool costsMoney() const override { return true; }
    std::string name() const override { return "scripted"; }
    bool validate(std::string & /*error*/) const override { return true; }

private:
    std::shared_ptr<Script> script_;
};

struct Chat
{
    explicit Chat(std::vector<std::optional<Strings>> answers, ChatOptions options = {})
        : script(std::make_shared<Script>(Script{std::move(answers)})),
          session(std::make_unique<ScriptedBackend>(script), Library(), std::move(options))
    {
    }

    void wait()
    {
        while (session.busy())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            session.update();
        }
    }
    void send(const std::string &text)
    {
        EXPECT_TRUE(session.submit(text));
        wait();
    }
    std::string last() const { return session.messages().back().text; }
    std::string titles() const
    {
        std::string all;
        for (const TrackMetadata &track : session.playlist())
        {
            all += track.title.value_or("?") + " ";
        }
        return all;
    }

    std::shared_ptr<Script> script;
    ChatSession session;
};
} // namespace

TEST(ChatSession, MakesAPlaylistAndThenChangesIt)
{
    Chat chat({Strings{"0", "1"}, Strings{"1", "2"}, Strings{"2"}, Strings{"5"}});
    EXPECT_TRUE(chat.session.update());
    EXPECT_FALSE(chat.session.update()); // Nothing new
    EXPECT_EQ(chat.session.cost(), "nothing");
    chat.send("  something calm ");
    EXPECT_EQ(chat.titles(), "T0 T1 ");
    EXPECT_EQ(chat.last(), "Made a playlist: 2 tracks, 2 min.");
    EXPECT_FALSE(chat.session.isSaved());
    EXPECT_EQ(chat.session.cost(), "about $0.0100");

    chat.send("slower");
    EXPECT_EQ(chat.titles(), "T1 T2 ");
    EXPECT_EQ(chat.last(), "Changed the playlist: 2 tracks, 2 min.");
    chat.send("even slower");
    chat.send("/NEW party music");
    EXPECT_EQ(chat.titles(), "T5 ");
    EXPECT_EQ(chat.session.cost(), "about $0.0400");
    EXPECT_EQ(chat.session.playlistNumber(), 4u);

    // Later messages can be about earlier ones, until there is a new playlist
    ASSERT_EQ(chat.script->prompts.size(), 4u);
    EXPECT_EQ(chat.script->prompts[0], "something calm");
    EXPECT_EQ(chat.script->prompts[2], "even slower\n\nThe playlist already follows my earlier requests, the oldest "
                                       "first:\n- something calm\n- slower");
    EXPECT_EQ(chat.script->prompts[3], "party music");
    EXPECT_EQ(chat.script->current, (std::vector<std::vector<size_t>>{{}, {0, 1}, {1, 2}, {}}));
}

TEST(ChatSession, KeepsThePlaylistWhenARequestFails)
{
    ChatOptions options;
    options.playlist = {Library()[3]};
    Chat chat({std::nullopt}, std::move(options));
    chat.send("louder");
    EXPECT_EQ(chat.titles(), "T3 ");
    EXPECT_TRUE(chat.session.isSaved()); // Nothing of it would be lost
    EXPECT_EQ(chat.last(), "Failed to generate AI playlist");
    chat.script->fail = true;
    chat.send("louder");
    EXPECT_EQ(chat.last(), "out of tape");
    EXPECT_EQ(chat.session.messages().back().from, ChatMessage::From::Error);
    EXPECT_EQ(chat.script->prompts[1], "louder"); // The one that failed isn't an earlier request
}

TEST(ChatSession, CanBeCanceled)
{
    Chat chat({Strings{"0"}});
    chat.script->wait_for_stop = true;
    EXPECT_TRUE(chat.session.submit("anything"));
    EXPECT_TRUE(chat.session.busy());
    // Another message has to wait, but not a command
    EXPECT_FALSE(chat.session.submit("something else"));
    EXPECT_FALSE(chat.session.submit("/new something else"));
    EXPECT_TRUE(chat.session.submit("/help"));
    chat.session.cancel();
    chat.wait();
    EXPECT_TRUE(chat.session.playlist().empty());
    EXPECT_EQ(chat.last(), "Canceled. The request may still cost something.");

    // Leaving stops it too
    EXPECT_TRUE(chat.session.submit("anything"));
    chat.send("/quit");
    EXPECT_TRUE(chat.session.finished());
}

TEST(ChatSession, SavesAndAsksBeforeReplacingAFile)
{
    const TempDir dir;
    const ScopedEnv home("HOME", dir.path().string());
    Chat chat({Strings{"0"}, Strings{"1"}});
    chat.send("/save");
    EXPECT_EQ(chat.last(), "There is no playlist to save yet.");
    chat.send("one");
    chat.send("/save");
    EXPECT_NE(chat.last().find("Give the file a name"), std::string::npos);
    chat.send("/save ~/My mix vol. 2");
    EXPECT_EQ(chat.last(), "Saved as " + dir.file("My mix vol. 2.m3u") + ".");
    EXPECT_EQ(ReadFile(dir.file("My mix vol. 2.m3u")), "#EXTM3U\n#EXTINF:60,Artist 0 - T0\n/lib/T0.mp3\n");
    EXPECT_TRUE(chat.session.isSaved());

    // Its own file is replaced without asking, others aren't
    chat.send("two");
    chat.send("/save");
    EXPECT_TRUE(chat.session.isSaved());
    WriteFile(dir.file("old.txt"), "old");
    for (const char *answer : {"no", "/help"})
    {
        chat.send("/save " + dir.file("old.txt"));
        EXPECT_EQ(chat.last(), dir.file("old.txt") + " already exists. Replace it? (yes or no)");
        chat.send(answer);
        EXPECT_EQ(ReadFile(dir.file("old.txt")), "old");
    }
    chat.send("/save " + dir.file("old.txt"));
    chat.send("Yes");
    EXPECT_EQ(ReadFile(dir.file("old.txt")), "/lib/T1.mp3\n");

    chat.send("/save " + dir.file("missing/x.m3u"));
    EXPECT_EQ(chat.session.messages().back().from, ChatMessage::From::Error);
    EXPECT_EQ(chat.last(), "Could not open file for writing: " + dir.file("missing/x.m3u"));
}

TEST(ChatSession, AsksBeforeLeavingAnUnsavedPlaylist)
{
    Chat chat({Strings{"0"}});
    chat.send("one");
    chat.send("/quit");
    EXPECT_FALSE(chat.session.finished());
    chat.send("no");
    EXPECT_FALSE(chat.session.finished());
    chat.session.quit(); // Ctrl-C
    EXPECT_FALSE(chat.session.finished());
    chat.session.quit();
    EXPECT_TRUE(chat.session.finished());
}

TEST(ChatSession, ExplainsWhatItDoesNotUnderstand)
{
    Chat chat({Strings{"0"}});
    chat.send("/dance now");
    EXPECT_EQ(chat.last(), "There is no command /dance. /help shows them all.");
    chat.send("/new");
    EXPECT_EQ(chat.session.messages().back().from, ChatMessage::From::Error);
    chat.send("   ");
    chat.send("yes"); // Not an answer to anything
    EXPECT_EQ(chat.script->prompts, (Strings{"yes"}));
}

TEST(ChatSession, SearchesAnewWithTheKeywordBackend)
{
    ChatOptions options;
    options.playlist = {Library()[3]};
    options.rules.length.tracks = 1;
    options.rules.variety = {2, true};
    ChatSession session(std::make_unique<KeywordBackend>(), Library(), std::move(options));
    EXPECT_EQ(session.cost(), "");
    EXPECT_EQ(session.rules(), "1 track, at most 2 per artist, artists apart");
    session.submit("T4");
    while (session.busy())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        session.update();
    }
    ASSERT_EQ(session.playlist().size(), 1u);
    EXPECT_EQ(session.playlist()[0].title, "T4");
}
