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
    std::vector<std::string> library; // the titles
};

class ScriptedBackend : public AIBackend
{
public:
    explicit ScriptedBackend(std::shared_ptr<Script> script) : script_(std::move(script)) {}

    std::optional<Strings> generate(const std::string &prompt, const std::vector<TrackMetadata> &library,
                                    StreamCallback /*callback*/, bool /*verbose*/, const TrackMetadata * /*like*/) override
    {
        script_->prompts.push_back(prompt);
        script_->current.push_back(current_);
        std::string titles;
        for (const TrackMetadata &track : library)
        {
            titles += track.title.value_or("?") + " ";
        }
        script_->library.push_back(titles);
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
    EXPECT_EQ(ReadFile(dir.file("My mix vol. 2.m3u")), "#EXTM3U\n# Prompt: one\n#EXTINF:60,Artist 0 - T0\n/lib/T0.mp3\n");
    EXPECT_TRUE(chat.session.isSaved());

    // Its own file is replaced without asking, others aren't
    chat.send("two");
    chat.send("/save");
    EXPECT_TRUE(chat.session.isSaved());
    WriteFile(dir.file("old.txt"), "old");
    for (const char *answer : {"no", "/help"})
    {
        EXPECT_FALSE(chat.session.isAnswer("no")); // Nothing was asked
        chat.send("/save " + dir.file("old.txt"));
        EXPECT_EQ(chat.last(), dir.file("old.txt") + " already exists. Replace it? (yes or no)");
        EXPECT_TRUE(chat.session.isAnswer(" No "));
        EXPECT_FALSE(chat.session.isAnswer("/help"));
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

TEST(ChatSession, SavesTheRequestsThatLedToThePlaylist)
{
    const TempDir dir;
    ChatOptions options;
    options.playlist = {Library()[0]};
    options.playlist[0].reason = "Calm";
    options.requests = {"jazz"};
    Chat chat({Strings{"0"}, Strings{"1"}}, std::move(options));
    chat.send("slower");
    // The backend knows those from the file, too
    EXPECT_NE(chat.script->prompts[0].find("- jazz"), std::string::npos);
    const std::string file = dir.file("a.m3u");
    chat.send("/save " + file);
    EXPECT_EQ(ReadFile(file), "#EXTM3U\n# Prompt: jazz\n# Prompt: slower\n# Reason: Calm\n"
                              "#EXTINF:60,Artist 0 - T0\n/lib/T0.mp3\n");
    chat.send("/undo");
    chat.send("/save");
    EXPECT_EQ(ReadFile(file).find("slower"), std::string::npos);
    chat.send("/new rock");
    chat.send("/save");
    EXPECT_EQ(ReadFile(file), "#EXTM3U\n# Prompt: rock\n#EXTINF:60,Artist 1 - T1\n/lib/T1.mp3\n");
}

TEST(ChatSession, SavesRelativePathsButPlaysFromAnywhere)
{
    const TempDir dir;
    const ScopedEnv home("HOME", dir.path().string());
    ChatOptions options;
    options.relative_paths = true;
    Chat chat({Strings{"0"}}, std::move(options));
    chat.send("one");
    chat.send("/play"); // From a file in the cache folder
    const auto played = chat.session.takeFileToPlay();
    ASSERT_TRUE(played);
    EXPECT_TRUE(ReadFile(*played).ends_with("\n/lib/T0.mp3\n"));
    chat.send("/save " + dir.file("a.txt"));
    const std::string saved = ReadFile(dir.file("a.txt"));
    EXPECT_TRUE(saved.starts_with("../") && saved.ends_with("/lib/T0.mp3\n")) << saved;
}

TEST(ChatSession, DoesNotSaveUnderTheNameOfAFolder)
{
    const TempDir dir;
    Chat chat({Strings{"0"}, Strings{"1"}});
    chat.send("something");
    for (const std::string &name : {dir.path().string() + "/", dir.file("."), dir.file("..")})
    {
        chat.send("/save " + name);
        EXPECT_TRUE(chat.last().starts_with(name + " is a folder.")) << chat.last();
        EXPECT_FALSE(chat.session.isSaved());
    }
    EXPECT_TRUE(std::filesystem::is_empty(dir.path()));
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

TEST(ChatSession, EditsByHand)
{
    Chat chat({Strings{"0", "1", "2", "3"}});
    EXPECT_FALSE(chat.session.remove(0)); // Nothing there yet
    EXPECT_EQ(chat.session.undo(), "There is nothing to undo");
    chat.send("four");
    EXPECT_TRUE(chat.session.remove(1));
    EXPECT_TRUE(chat.session.move(0, 1));
    EXPECT_TRUE(chat.session.move(1, 1));
    EXPECT_EQ(chat.titles(), "T2 T3 T0 ");
    EXPECT_FALSE(chat.session.move(2, 1));
    EXPECT_FALSE(chat.session.move(0, -1));
    EXPECT_FALSE(chat.session.remove(3));

    // Moving one track counts as one change
    EXPECT_EQ(chat.session.undo(), "Undid moving \"T0\"");
    EXPECT_EQ(chat.titles(), "T0 T2 T3 ");
    EXPECT_EQ(chat.session.undo(), "Undid removing \"T1\"");
    EXPECT_EQ(chat.session.undo(), "Undid \"four\"");
    EXPECT_EQ(chat.titles(), "");
    EXPECT_EQ(chat.session.redo(), "Redid \"four\"");
    EXPECT_EQ(chat.session.redo(), "Redid removing \"T1\"");
    EXPECT_EQ(chat.titles(), "T0 T2 T3 ");
    EXPECT_TRUE(chat.session.togglePin(0));
    EXPECT_TRUE(chat.session.isPinned(0));
    EXPECT_EQ(chat.session.redo(), "There is nothing to redo"); // A new change ends that
    chat.send("/undo");
    EXPECT_EQ(chat.last(), "Undid pinning \"T0\"");
    EXPECT_FALSE(chat.session.isPinned(0));
}

TEST(ChatSession, KnowsWhichVersionIsSaved)
{
    const TempDir dir;
    Chat chat({Strings{"0", "1"}});
    chat.send("two");
    chat.send("/save " + dir.file("a.m3u"));
    EXPECT_TRUE(chat.session.togglePin(0)); // Not in the file anyway
    EXPECT_TRUE(chat.session.isSaved());
    EXPECT_TRUE(chat.session.remove(0));
    EXPECT_FALSE(chat.session.isSaved());
    chat.session.undo();
    EXPECT_TRUE(chat.session.isSaved());
}

TEST(ChatSession, TheBackendKeepsToTheEdits)
{
    Chat chat({Strings{"0", "1", "2", "3"}, Strings{"3"}, Strings{"4"}});
    chat.send("four");
    chat.session.togglePin(1);
    chat.session.remove(2);
    chat.send("fewer");
    // Without T2, the fourth of what is left is T4. T1 comes back, as it is pinned.
    EXPECT_EQ(chat.script->library[1], "T0 T1 T3 T4 T5 ");
    EXPECT_EQ(chat.titles(), "T1 T4 ");
    EXPECT_TRUE(chat.session.isPinned(0));

    // Undoing takes back the request too
    chat.session.undo();
    EXPECT_EQ(chat.titles(), "T0 T1 T3 ");
    chat.send("/new other");
    EXPECT_EQ(chat.titles(), "T4 ");
    EXPECT_EQ(chat.script->library[2], "T0 T1 T2 T3 T4 T5 ");
    EXPECT_FALSE(chat.session.isPinned(0));
}

TEST(ChatSession, ForgetsRequestsThatWereUndone)
{
    Chat chat({Strings{"0", "1"}, Strings{"1"}});
    chat.send("calm");
    chat.send("loud");
    chat.session.undo();
    chat.send("short");
    EXPECT_EQ(chat.script->prompts[2], "short\n\nThe playlist already follows my earlier requests, the oldest first:\n"
                                       "- calm");
}

TEST(ChatSession, NothingChangesWhileTheBackendWorks)
{
    Chat chat({Strings{"0", "1"}});
    chat.send("two");
    chat.script->wait_for_stop = true;
    EXPECT_TRUE(chat.session.submit("more"));
    EXPECT_FALSE(chat.session.remove(0));
    EXPECT_FALSE(chat.session.move(0, 1));
    EXPECT_FALSE(chat.session.togglePin(0));
    EXPECT_EQ(chat.session.undo(), "Not while a playlist is being made");
    EXPECT_FALSE(chat.session.submit("/tracks 5"));
    EXPECT_FALSE(chat.session.submit("/undo"));
    EXPECT_TRUE(chat.session.submit("/options"));
    chat.session.cancel();
    chat.wait();
    EXPECT_EQ(chat.titles(), "T0 T1 ");
}

TEST(ChatSession, ChangesTheRules)
{
    std::vector<std::optional<Strings>> answers = {Strings{"0", "1"}, Strings{"0"}};
    Chat chat(std::move(answers));
    chat.send("two");
    chat.session.togglePin(0);
    chat.send("/artist Artist 0; Artist 5");
    EXPECT_EQ(chat.last(), "From your next message on: artist: Artist 0 or Artist 5. There are 2 of 6 tracks to choose from.");
    chat.send("/artist Nobody");
    EXPECT_EQ(chat.last(), "No tracks in the library match that, so nothing has changed.");
    EXPECT_EQ(chat.session.rules(), "artist: Artist 0 or Artist 5");
    chat.send("/artist Artist 5; Artist 4");
    chat.send("another");
    // T0 is pinned, so it stays although it doesn't match, and T1 has to go
    EXPECT_EQ(chat.script->library[1], "T4 T5 T0 ");
    EXPECT_EQ(chat.titles(), "T0 T4 ");
    chat.send("/tracks 0");
    EXPECT_EQ(chat.session.messages().back().from, ChatMessage::From::Error);
    chat.send("/options");
    EXPECT_EQ(chat.last(), "Backend: scripted\nRules: artist: Artist 5 or Artist 4\nTracks to choose from: 2 of 6");
    EXPECT_EQ(chat.script->prompts.size(), 2u); // Commands ask nothing
}

TEST(ChatSession, SwitchesTheBackend)
{
    ChatOptions options;
    BackendOptions asked;
    options.create_backend = [&asked](const BackendOptions &wanted, const Reporter &reporter)
    {
        asked = wanted;
        if (wanted.type != "keyword")
        {
            reporter.error("no such luck");
            return std::unique_ptr<AIBackend>();
        }
        return std::unique_ptr<AIBackend>(std::make_unique<KeywordBackend>());
    };
    Chat chat({Strings{"0", "1"}}, std::move(options));
    chat.send("two");
    chat.session.togglePin(1);
    chat.send("/backend ChatGPT Best");
    EXPECT_EQ(asked.type, "chatgpt");
    EXPECT_EQ(asked.chatgpt_model, "Best");
    EXPECT_EQ(chat.last(), "no such luck");
    EXPECT_EQ(chat.session.backendName(), "scripted");
    chat.send("/backend");
    EXPECT_EQ(chat.session.messages().back().from, ChatMessage::From::Error);
    chat.send("/backend keyword");
    EXPECT_EQ(asked.chatgpt_model, "fast"); // The one that didn't work isn't kept
    EXPECT_EQ(chat.session.cost(), "about $0.0100"); // It has still been spent
    chat.send("T4");
    EXPECT_EQ(chat.titles(), "T1 T4 "); // With the pinned track
}

TEST(ChatSession, GivesThePlayerAFile)
{
    const TempDir dir;
    const ScopedEnv home("HOME", dir.path().string());
    Chat chat({Strings{"0", "1"}});
    chat.send("/play");
    EXPECT_FALSE(chat.session.takeFileToPlay());
    chat.send("two");
    chat.send("/play");
    EXPECT_EQ(chat.session.takeFileToPlay(), dir.file(".cache/vibe-playlist/chat.m3u"));
    EXPECT_FALSE(chat.session.takeFileToPlay()); // Only once
    EXPECT_NE(ReadFile(dir.file(".cache/vibe-playlist/chat.m3u")).find("/lib/T1.mp3"), std::string::npos);
    EXPECT_FALSE(chat.session.isSaved());
    chat.send("/save " + dir.file("mine.m3u"));
    chat.send("/play");
    EXPECT_EQ(chat.session.takeFileToPlay(), std::filesystem::weakly_canonical(dir.file("mine.m3u")).string());
}

TEST(ChatSession, GoesBackToThePlayerThatStartedIt)
{
    const TempDir dir;
    const auto start = [&](std::vector<TrackMetadata> playlist)
    {
        ChatOptions options;
        options.file_for_player = dir.file("answer.m3u");
        options.playlist = std::move(playlist);
        return std::make_unique<Chat>(std::vector<std::optional<Strings>>{Strings{"0"}, Strings{"1"}}, std::move(options));
    };

    // Nothing to play yet
    auto chat = start({});
    chat->send("/play");
    EXPECT_FALSE(chat->session.finished());

    // An unsaved playlist
    chat->send("one");
    chat->send("/play");
    EXPECT_TRUE(chat->session.finished());
    EXPECT_EQ(chat->session.fileForPlayer(), dir.file("answer.m3u"));
    EXPECT_NE(ReadFile(dir.file("answer.m3u")).find("/lib/T0.mp3"), std::string::npos);

    // A saved one, with changes after that or without
    const std::string file = dir.file("a.m3u");
    chat = start({});
    chat->send("one");
    chat->send("/save " + file);
    chat->send("two");
    chat->send("/quit");
    EXPECT_FALSE(chat->session.finished());
    chat->send("yes");
    EXPECT_TRUE(chat->session.finished());
    EXPECT_EQ(chat->session.fileForPlayer(), file);
    chat = start({});
    chat->send("one");
    chat->send("/save " + dir.file("b.m3u"));
    chat->send("/play");
    EXPECT_EQ(chat->session.fileForPlayer(), dir.file("b.m3u"));

    // Nothing has changed
    chat = start({Library()[2]});
    chat->send("/quit");
    EXPECT_TRUE(chat->session.finished());
    EXPECT_FALSE(chat->session.fileForPlayer());
}
