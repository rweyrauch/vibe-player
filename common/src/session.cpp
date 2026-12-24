/*
 * vibe-player
 * common/src/session.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "session.h"
#include "text_util.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <system_error>

#include <unistd.h>

#include <spdlog/spdlog.h>

namespace fs = std::filesystem;

// The file is text: a header line, "name value" lines, an empty line, and then
// one path per line. Not JSON, as paths may not be valid UTF-8.
namespace
{
    constexpr const char *kHeader = "vibe-player session 1";

    const char *RepeatName(RepeatMode repeat)
    {
        switch (repeat)
        {
        case RepeatMode::All:
            return "all";
        case RepeatMode::One:
            return "one";
        case RepeatMode::Off:
            break;
        }
        return "off";
    }

    std::optional<Session> ReadSession(std::istream &in)
    {
        Session session;
        std::string line;
        if (!std::getline(in, line) || line != kHeader)
        {
            return std::nullopt;
        }
        while (std::getline(in, line) && !line.empty())
        {
            const size_t space = line.find(' ');
            const std::string name = line.substr(0, space);
            const std::string value = space == std::string::npos ? "" : line.substr(space + 1);
            std::istringstream numbers(value);
            if (name == "source")
            {
                session.source = value;
            }
            else if (name == "index")
            {
                numbers >> session.index;
            }
            else if (name == "position")
            {
                numbers >> session.position_ms;
            }
            else if (name == "repeat")
            {
                session.repeat = value == "all" ? RepeatMode::All : value == "one" ? RepeatMode::One : RepeatMode::Off;
            }
            else if (name == "order")
            {
                for (size_t index = 0; numbers >> index;)
                {
                    session.order.push_back(index);
                }
            }
        }
        while (std::getline(in, line))
        {
            session.paths.push_back(line);
        }
        if (session.index >= session.paths.size() || session.position_ms < 0)
        {
            return std::nullopt;
        }
        return session;
    }

    bool HasTracks(const Playlist &playlist, const std::vector<std::string> &paths)
    {
        return std::ranges::equal(playlist.tracks(), paths, {}, &TrackMetadata::filepath);
    }
} // namespace

std::string Session::description() const
{
    const int64_t seconds = position_ms / 1000;
    std::ostringstream out;
    out << (source.empty() ? "the playlist from standard input" : SafeText(fs::path(source).filename().string()))
        << ", track " << index + 1 << " of " << paths.size() << " at " << seconds / 60 << ":" << std::setw(2)
        << std::setfill('0') << seconds % 60;
    return out.str();
}

std::string SessionPath()
{
    const char *home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.local/state/vibe-player/session";
}

std::optional<Session> LoadSession()
{
    const std::string path = SessionPath();
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return std::nullopt;
    }
    std::optional<Session> session = ReadSession(in);
    if (!session)
    {
        spdlog::warn("Ignoring the saved session: {} is damaged or from another version", SafeText(path));
    }
    return session;
}

bool SaveSession(const Session &session)
{
    const auto breaks_line = [](const std::string &text) { return text.find('\n') != std::string::npos; };
    if (session.paths.empty() || breaks_line(session.source) || std::ranges::any_of(session.paths, breaks_line))
    {
        spdlog::warn("Can't save the session: a file name contains a line break");
        return false;
    }

    // Write a new file and put it in place of the old one, which is then never
    // left half written. Each player has its own, as two may be running.
    const std::string path = SessionPath();
    const std::string temporary = path + "." + std::to_string(getpid());
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(temporary, std::ios::binary);
    out << kHeader << "\n"
        << "source " << session.source << "\n"
        << "index " << session.index << "\n"
        << "position " << session.position_ms << "\n"
        << "repeat " << RepeatName(session.repeat) << "\n";
    if (!session.order.empty())
    {
        out << "order";
        for (const size_t index : session.order)
        {
            out << " " << index;
        }
        out << "\n";
    }
    out << "\n";
    for (const std::string &track : session.paths)
    {
        out << track << "\n";
    }
    out.close();
    if (out)
    {
        fs::rename(temporary, path, ec);
    }
    if (!out || ec)
    {
        spdlog::warn("Can't save the session to {}", SafeText(path));
        fs::remove(temporary, ec);
        return false;
    }
    return true;
}

void ClearSession()
{
    std::error_code ec;
    fs::remove(SessionPath(), ec);
}

Session CurrentSession(const std::string &source, const Playlist &playlist, const AudioPlayer &player,
                       RepeatMode repeat)
{
    Session session;
    session.source = source;
    session.paths.reserve(playlist.size());
    for (const TrackMetadata &track : playlist.tracks())
    {
        session.paths.push_back(track.filepath);
    }
    session.index = playlist.currentIndex();
    session.position_ms = player.getPosition();
    session.repeat = repeat;
    session.order = playlist.playOrder();
    return session;
}

bool MatchSession(const Session &session, const std::string &source, Playlist &playlist)
{
    if (HasTracks(playlist, session.paths))
    {
        playlist.setPlayOrder(session.order);
        playlist.setIndex(session.index);
        return true;
    }
    if (source.empty() || source != session.source)
    {
        return false;
    }

    // The playlist file was edited: look for the track, first where it was
    const std::vector<TrackMetadata> &tracks = playlist.tracks();
    const std::string &path = session.paths[session.index];
    size_t index = session.index;
    if (index >= tracks.size() || tracks[index].filepath != path)
    {
        index = static_cast<size_t>(std::ranges::find(tracks, path, &TrackMetadata::filepath) - tracks.begin());
    }
    if (index >= tracks.size())
    {
        return false;
    }
    playlist.setIndex(index);
    return true;
}

std::optional<Session> ChooseSession(bool resume, bool may_ask)
{
    std::optional<Session> session = LoadSession();
    if (resume)
    {
        if (!session)
        {
            std::cerr << "Error: There is nothing to resume" << std::endl;
        }
        return session;
    }

    if (session && may_ask && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO))
    {
        std::cout << "Continue " << session->description() << "? [Y/n] " << std::flush;
        std::string answer;
        if (std::getline(std::cin, answer) && (answer.empty() || answer[0] == 'y' || answer[0] == 'Y'))
        {
            return session;
        }
    }

    std::cerr << "Error: Please specify a playlist file, --stdin, or --file";
    if (session)
    {
        std::cerr << ",\nor --resume to continue " << session->description();
    }
    std::cerr << std::endl;
    return std::nullopt;
}
