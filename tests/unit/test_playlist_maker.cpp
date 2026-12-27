/*
 * vibe-player
 * tests/unit/test_playlist_maker.cpp
 *
 * Making playlists with a backend and without, its messages, and canceling.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_keyword.h"
#include "http_post.h"
#include "playlist_maker.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
using Strings = std::vector<std::string>;

// Eight tracks: four by A, two by B, two by C
std::vector<TrackMetadata> Library()
{
    std::vector<TrackMetadata> library;
    const std::string artists = "AAAABBCC";
    library.reserve(artists.size());
    for (const char artist : artists)
    {
        TrackMetadata t;
        t.title = std::string(1, artist) + std::to_string(library.size());
        t.artist = std::string(1, artist);
        t.genre = "Rock";
        t.filename = *t.title + ".mp3";
        t.filepath = "/lib/" + t.filename;
        t.duration_ms = 240'000;
        library.push_back(t);
    }
    return library;
}

std::string Titles(const std::optional<std::vector<TrackMetadata>> &tracks)
{
    std::string titles;
    for (const TrackMetadata &track : tracks.value_or(std::vector<TrackMetadata>()))
        titles += (titles.empty() ? "" : " ") + track.title.value_or("?");
    return titles;
}

Strings Reasons(const std::optional<std::vector<TrackMetadata>> &tracks)
{
    Strings reasons;
    for (const TrackMetadata &track : tracks.value_or(std::vector<TrackMetadata>()))
        reasons.push_back(track.reason);
    return reasons;
}

// Chooses the tracks it is told to
class FakeBackend : public AIBackend
{
public:
    explicit FakeBackend(std::optional<Strings> answer) : answer_(std::move(answer)) {}

    std::optional<Strings> generate(const std::string & /*prompt*/, const std::vector<TrackMetadata> &library,
                                    StreamCallback /*callback*/, bool /*verbose*/, const TrackMetadata * /*like*/) override
    {
        asked_for = track_count_;
        library_size = library.size();
        current = current_;
        pinned = pinned_;
        if (want_reasons_)
            reasons_ = give_reasons;
        asked_for_reasons = shouldGiveReasons();
        reporter_.info("working");
        while (wait_for_stop && !stop_.stop_requested())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return answer_;
    }
    std::string name() const override { return "fake"; }
    bool validate(std::string & /*error*/) const override { return true; }

    size_t asked_for = 0;
    size_t library_size = 0;
    std::vector<size_t> current;
    std::vector<size_t> pinned;
    bool wait_for_stop = false;
    std::unordered_map<size_t, std::string> give_reasons;
    bool asked_for_reasons = false;

private:
    std::optional<Strings> answer_;
};

// Collects messages, each with E, W or I in front
struct Messages
{
    Strings texts;
    Reporter reporter{[this](MessageKind kind, const std::string &text)
                      { texts.push_back((kind == MessageKind::Error     ? "E "
                                         : kind == MessageKind::Warning ? "W "
                                                                        : "I ") + text); }};
};
} // namespace

TEST(PlaylistMaker, TakesWhatTheBackendChooses)
{
    Messages messages;
    FakeBackend backend(Strings{"5", "0", "99", "x", "7"}); // two of them make no sense
    EXPECT_EQ(Titles(MakePlaylist(&backend, Library(), {}, messages.reporter)), "B5 A0 C7");
    EXPECT_EQ(messages.texts, (Strings{"I working"}));
    EXPECT_EQ(backend.asked_for, 0u);
}

TEST(PlaylistMaker, EnforcesLengthAndVariety)
{
    Messages messages;
    FakeBackend backend(Strings{"0", "1", "2", "4"});
    PlaylistRequest request;
    request.length.tracks = 6;
    request.variety = {2, true};
    const auto tracks = MakePlaylist(&backend, Library(), request, messages.reporter);
    ASSERT_TRUE(tracks);
    EXPECT_EQ(tracks->size(), 6u);
    EXPECT_FALSE(HasArtistTwiceInARow(*tracks));
    EXPECT_EQ(backend.asked_for, 8u);
    EXPECT_EQ(messages.texts, (Strings{"I working", "I Left out 1 track over the limit per artist",
                                       "I Added 3 similar tracks to reach the length", "I Playlist: 6 tracks, 24 min"}));

    // The same backend without a length again
    MakePlaylist(&backend, Library(), {}, messages.reporter);
    EXPECT_EQ(backend.asked_for, 0u);
}

TEST(PlaylistMaker, PutsTheSongToFindMoreLikeFirst)
{
    Messages messages;
    FakeBackend backend(Strings{"1", "0", "4"});
    PlaylistRequest request;
    request.like = Library()[0];
    EXPECT_EQ(Titles(MakePlaylist(&backend, Library(), request, messages.reporter)), "A0 A1 B4");
    request.shuffle = true;
    for (int i = 0; i < 10; ++i)
        EXPECT_TRUE(Titles(MakePlaylist(&backend, Library(), request, messages.reporter)).starts_with("A0 "));
}

TEST(PlaylistMaker, RefinesAPlaylist)
{
    Messages messages;
    const std::vector<TrackMetadata> library = Library();
    TrackMetadata outside = library[0];
    outside.title = "X";
    outside.filepath = "/elsewhere/X.mp3";
    PlaylistRequest request;
    request.prompt = "but slower";
    request.refine = {library[4], outside, library[1], library[4]};

    // The track that isn't in the library gets the next place after it
    FakeBackend backend(Strings{"4", "8", "6"});
    EXPECT_EQ(Titles(MakePlaylist(&backend, library, request, messages.reporter)), "B4 X C6");
    EXPECT_EQ(backend.current, (std::vector<size_t>{4, 8, 1}));
    EXPECT_EQ(backend.library_size, 9u);
    EXPECT_EQ(messages.texts, (Strings{"I working", "I Kept 2 tracks, removed 1, added 1"}));

    // What the backend took out doesn't come back to reach the length
    request.length.tracks = 9;
    const std::string titles = Titles(MakePlaylist(&backend, library, request, messages.reporter));
    EXPECT_TRUE(titles.starts_with("B4 X C6 ")) << titles;
    EXPECT_EQ(titles.find("A1"), std::string::npos) << titles;

    // The same backend makes a new playlist after that
    MakePlaylist(&backend, library, {}, messages.reporter);
    EXPECT_TRUE(backend.current.empty());
    EXPECT_EQ(backend.library_size, 8u);
}

TEST(PlaylistMaker, KeepsTheReasons)
{
    Messages messages;
    const std::vector<TrackMetadata> library = Library();
    FakeBackend backend(Strings{"4", "0"});
    backend.give_reasons = {{0, "Calm"}, {4, "Loud"}};
    PlaylistRequest request;
    EXPECT_EQ(Reasons(MakePlaylist(&backend, library, request, messages.reporter)), (Strings{"", ""}));
    request.reasons = true;
    request.like = library[6];
    EXPECT_EQ(Reasons(MakePlaylist(&backend, library, request, messages.reporter)),
              (Strings{"The song to find more like", "Loud", "Calm"}));
    request.like.reset();
    request.length.tracks = 3;
    EXPECT_EQ(Reasons(MakePlaylist(&backend, library, request, messages.reporter)),
              (Strings{"Loud", "Calm", "Similar to the others, added to reach the length"}));
    EXPECT_TRUE(backend.asked_for_reasons);
    // They might not fit in the reply for a long playlist
    std::vector<TrackMetadata> large(200, library[0]);
    for (size_t i = 0; i < large.size(); ++i)
        large[i].filepath = "/lib/" + std::to_string(i) + ".mp3";
    request.length.tracks = 150;
    MakePlaylist(&backend, large, request, messages.reporter);
    EXPECT_FALSE(backend.asked_for_reasons);
    request.length = {};

    // Tracks that stay keep theirs, also when they are pinned and left out
    request.refine = {library[1], library[4], library[2]};
    request.refine[0].reason = "Old A1";
    request.refine[1].reason = "Old B4";
    request.refine[2].reason = "Old A2";
    request.pinned = {request.refine[2]};
    FakeBackend refiner(Strings{"4", "1", "5"});
    refiner.give_reasons = {{4, "New B4"}, {1, ""}};
    const auto tracks = MakePlaylist(&refiner, library, request, messages.reporter);
    EXPECT_EQ(Titles(tracks), "B4 A2 A1 B5");
    EXPECT_EQ(Reasons(tracks), (Strings{"New B4", "Old A2", "Old A1", ""}));
}

TEST(PlaylistMaker, ReadsTheReasonsOfAPlaylistToRefine)
{
    const std::vector<TrackMetadata> library = Library();
    const auto playlist = Playlist::fromText("# Reason: Gone\n/gone.mp3\n/lib/A0.mp3\n# Reason: Calm\n/lib/B4.mp3\n", "", "x");
    ASSERT_TRUE(playlist);
    Messages messages;
    EXPECT_EQ(Reasons(TracksToRefine(*playlist, library, {}, messages.reporter)), (Strings{"", "Calm"}));
}

TEST(PlaylistMaker, PinnedTracksStay)
{
    Messages messages;
    const std::vector<TrackMetadata> library = Library();
    PlaylistRequest request;
    request.refine = {library[4], library[0], library[1], library[6]};
    request.pinned = {library[0], library[1]};

    // Left out by the backend, they go after the track they came after
    FakeBackend backend(Strings{"5", "4", "2"});
    EXPECT_EQ(Titles(MakePlaylist(&backend, library, request, messages.reporter)), "B5 B4 A0 A1 A2");
    EXPECT_EQ(backend.pinned, (std::vector<size_t>{0, 1}));
    FakeBackend kept(Strings{"1", "5", "0"});
    EXPECT_EQ(Titles(MakePlaylist(&kept, library, request, messages.reporter)), "A1 B5 A0");

    // The limits leave out others first
    request.variety.max_per_artist = 1;
    EXPECT_EQ(Titles(MakePlaylist(&backend, library, request, messages.reporter)), "B5 A0 A1");
    request.variety.max_per_artist = 0;
    request.length.tracks = 2;
    EXPECT_EQ(Titles(MakePlaylist(&backend, library, request, messages.reporter)), "A0 A1");
    request.length.tracks = 3;
    EXPECT_EQ(Titles(MakePlaylist(&backend, library, request, messages.reporter)), "B5 A0 A1");

    // Also in a new playlist
    request = {};
    request.pinned = {library[7]};
    EXPECT_EQ(Titles(MakePlaylist(&backend, library, request, messages.reporter)), "C7 B5 B4 A2");
    EXPECT_TRUE(backend.pinned.empty());
}

TEST(PlaylistMaker, SaysWhenItCannotRefine)
{
    Messages messages;
    PlaylistRequest request;
    request.prompt = "rock";
    request.refine = {Library()[0]};
    KeywordBackend keyword;
    EXPECT_FALSE(MakePlaylist(&keyword, Library(), request, messages.reporter));
    request.refine.resize(501);
    FakeBackend backend(Strings{"0"});
    EXPECT_FALSE(MakePlaylist(&backend, Library(), request, messages.reporter));
    EXPECT_EQ(messages.texts,
              (Strings{"E The keyword backend can't change a playlist: use claude, chatgpt or llamacpp",
                       "E The playlist is too long to change with AI: it has 501 tracks, and the most is 500"}));
}

TEST(PlaylistMaker, FindsTheTracksToRefine)
{
    namespace fs = std::filesystem;
    const TempDir dir;
    WriteFile(dir.file("music/a.mp3"), "x");
    WriteFile(dir.file("music/b.mp3"), "x");
    fs::create_symlink(dir.file("music"), dir.file("link"));

    // The library was scanned through a symbolic link
    std::vector<TrackMetadata> library = Library();
    library.resize(2);
    library[0].filepath = dir.file("link/a.mp3");
    library[1].filepath = dir.file("link/b.mp3");
    library[1].genre = "Jazz";
    const auto playlist = Playlist::fromPaths({"music/b.mp3", "link/a.mp3", "gone.mp3"}, dir.path().string());
    ASSERT_TRUE(playlist);

    Messages messages;
    TagFilter filter;
    const auto tracks = TracksToRefine(*playlist, library, filter, messages.reporter);
    ASSERT_EQ(Titles(tracks), "A1 A0");
    EXPECT_EQ((*tracks)[0].filepath, library[1].filepath);
    ASSERT_TRUE(filter.addGenre("jazz"));
    EXPECT_EQ(Titles(TracksToRefine(*playlist, library, filter, messages.reporter)), "A1");
    TagFilter polka;
    ASSERT_TRUE(polka.addGenre("polka"));
    EXPECT_FALSE(TracksToRefine(*playlist, library, polka, messages.reporter));
    const auto gone = Playlist::fromPaths({"/gone.mp3"});
    EXPECT_FALSE(TracksToRefine(*gone, library, {}, messages.reporter));
    const std::string left_out = "W Left out 1 track of the playlist that can't be read";
    EXPECT_EQ(messages.texts,
              (Strings{left_out, left_out, "I Left out 1 track of the playlist that the filters don't match", left_out,
                       "E No tracks in the playlist match --genre, --artist and --year", left_out,
                       "E None of the tracks in the playlist can be read"}));
}

TEST(PlaylistMaker, WorksWithoutABackend)
{
    Messages messages;
    PlaylistRequest request;
    EXPECT_EQ(Titles(MakePlaylist(nullptr, Library(), request, messages.reporter)), "A0 A1 A2 A3 B4 B5 C6 C7");
    EXPECT_TRUE(messages.texts.empty());
    request.variety.max_per_artist = 1;
    request.length.tracks = 9;
    EXPECT_EQ(Titles(MakePlaylist(nullptr, Library(), request, messages.reporter)), "A0 B4 C6");
    EXPECT_EQ(messages.texts, (Strings{"I Left out 5 tracks over the limit per artist",
                                       "W Not enough tracks to reach the length", "I Playlist: 3 tracks, 12 min"}));
}

TEST(PlaylistMaker, ReportsErrors)
{
    Messages messages;
    FakeBackend broken(std::nullopt), empty(Strings{});
    EXPECT_FALSE(MakePlaylist(&broken, Library(), {}, messages.reporter));
    EXPECT_FALSE(MakePlaylist(&empty, Library(), {}, messages.reporter));
    KeywordBackend keyword; // also passes its own messages on
    PlaylistRequest polka;
    polka.prompt = "polka";
    EXPECT_FALSE(MakePlaylist(&keyword, Library(), polka, messages.reporter));
    EXPECT_EQ(messages.texts, (Strings{"I working", "E Failed to generate AI playlist", "I working",
                                       "E AI generated empty playlist", "E No tracks matched the keywords",
                                       "E Failed to generate AI playlist"}));
}

TEST(PlaylistMaker, CanBeStopped)
{
    Messages messages;
    FakeBackend backend(Strings{"0"});
    backend.wait_for_stop = true;
    std::stop_source stop;
    std::thread canceler([&]
                         {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        stop.request_stop(); });
    EXPECT_FALSE(MakePlaylist(&backend, Library(), {}, messages.reporter, stop.get_token()));
    canceler.join();
    EXPECT_EQ(messages.texts, (Strings{"I working"})); // no error
}

TEST(PlaylistMaker, CreatesBackends)
{
    const ScopedEnv claude_key("ANTHROPIC_API_KEY", "test-key"), chatgpt_key("OPENAI_API_KEY", "");
    Messages messages;
    BackendOptions options;
    const auto claude = CreateBackend(options, messages.reporter);
    ASSERT_TRUE(claude);
    EXPECT_NE(claude->name().find("haiku"), std::string::npos);
    options.claude_model = "some-model";
    EXPECT_EQ(CreateBackend(options, messages.reporter)->name(), "Claude API (some-model)");
    options.type = "keyword";
    EXPECT_TRUE(CreateBackend(options, messages.reporter));
    EXPECT_TRUE(messages.texts.empty());

    for (const char *type : {"chatgpt", "llamacpp", "abacus"})
    {
        options.type = type;
        EXPECT_FALSE(CreateBackend(options, messages.reporter)) << type;
    }
    ASSERT_EQ(messages.texts.size(), 3u);
    EXPECT_TRUE(messages.texts[0].starts_with("E OPENAI_API_KEY environment variable not set"));
    EXPECT_TRUE(messages.texts[1].starts_with("E --ai-model required"));
    EXPECT_TRUE(messages.texts[2].starts_with("E Invalid AI backend 'abacus'"));
}

TEST(PlaylistMaker, ChoosesTheFormatByName)
{
    EXPECT_EQ(FormatForFile("a.M3U"), PlaylistFormat::M3U);
    EXPECT_EQ(FormatForFile("a.m3u8"), PlaylistFormat::M3U);
    EXPECT_EQ(FormatForFile("m3u"), PlaylistFormat::TEXT);
}

// With a server on this computer, which needs no network
TEST(PostJson, AnswersOrEndsWhenStopped)
{
    httplib::Server server;
    std::atomic<bool> let_go{false};
    std::atomic<int> waiting{0};
    server.Post("/echo", [](const httplib::Request &request, httplib::Response &response)
                { response.set_content(request.body, "application/json"); });
    server.Post("/slow", [&](const httplib::Request &, httplib::Response &)
                {
        ++waiting;
        while (!let_go)
            std::this_thread::sleep_for(std::chrono::milliseconds(1)); });
    const int port = server.bind_to_any_port("127.0.0.1");
    ASSERT_GT(port, 0);
    std::thread listening([&] { server.listen_after_bind(); });
    server.wait_until_ready();

    httplib::Client client("127.0.0.1", port);
    client.set_read_timeout(60, 0);
    std::stop_source unused;
    for (const std::stop_token &stop : {std::stop_token(), unused.get_token()})
    {
        const auto answer = PostJson(client, "/echo", {}, "[1]", stop);
        ASSERT_TRUE(answer);
        EXPECT_EQ(answer->body, "[1]");
    }

    // Stopped while the server thinks
    std::stop_source during;
    std::thread canceler([&]
                         {
        while (waiting == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        during.request_stop(); });
    EXPECT_FALSE(PostJson(client, "/slow", {}, "[]", during.get_token()));
    canceler.join();
    EXPECT_FALSE(let_go);

    // Stopped just as the request starts, and before it
    for (int i = 0; i < 20; ++i)
    {
        std::stop_source early;
        std::thread racer([&] { early.request_stop(); });
        EXPECT_FALSE(PostJson(client, "/slow", {}, "[]", early.get_token()));
        racer.join();
        EXPECT_FALSE(PostJson(client, "/slow", {}, "[]", early.get_token()));
    }

    let_go = true;
    // The client can be used again
    EXPECT_TRUE(PostJson(client, "/echo", {}, "[2]", unused.get_token()));
    server.stop();
    listening.join();
}

// The program would end if the signal got through, and take the test with it
TEST(PostJson, SurvivesStoppingWhileItSends)
{
    // Connections succeed, but nothing ever reads from them
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(listener, 0);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(address);
    auto *any_address = reinterpret_cast<sockaddr *>(&address);
    ASSERT_EQ(bind(listener, any_address, size), 0);
    ASSERT_EQ(listen(listener, 5), 0);
    ASSERT_EQ(getsockname(listener, any_address, &size), 0);

    // More than the network buffers hold, so that it is still sending when stopped
    std::string body;
    body.resize(50'000'000, 'x');

    // httplib::Server, in the other test, and Python turn the signal off
    const auto before = std::signal(SIGPIPE, SIG_DFL);
    {
        const NoBrokenPipeSignal no_signal;
        httplib::Client client("127.0.0.1", ntohs(address.sin_port));
        client.set_write_timeout(60, 0);
        std::stop_source stop;
        std::thread canceler([&]
                             {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            stop.request_stop(); });
        EXPECT_FALSE(PostJson(client, "/", {}, body, stop.get_token()));
        canceler.join();
        raise(SIGPIPE); // Also one that is still waiting at the end
    }
    sigset_t blocked;
    pthread_sigmask(SIG_SETMASK, nullptr, &blocked);
    EXPECT_EQ(sigismember(&blocked, SIGPIPE), 0);
    std::signal(SIGPIPE, before);
    close(listener);
}

TEST(CreateBackend, ReportsAModelFileItCannotLookAt)
{
    // Too long for a file name. A folder without permission would be no obstacle to root.
    BackendOptions options;
    options.type = "llamacpp";
    options.llama_model_path = std::string(1000, 'x');
    options.llama_context_size = 4096;
    options.llama_threads = 1;
    Messages messages;
    EXPECT_EQ(CreateBackend(options, messages.reporter), nullptr);
    ASSERT_EQ(messages.texts.size(), 1u);
    EXPECT_TRUE(messages.texts[0].starts_with("E Can't open the model file xxx")) << messages.texts[0];
}
