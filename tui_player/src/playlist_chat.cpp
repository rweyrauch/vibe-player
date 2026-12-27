/*
 * vibe-player
 * tui_player/src/playlist_chat.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "playlist_chat.h"
#include "run_program.h"
#include "text_util.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace
{
// A new folder that only the user can read, removed at the end
class PrivateFolder
{
public:
    PrivateFolder()
    {
        std::error_code ec;
        std::string path = (fs::temp_directory_path(ec) / "tui-player-XXXXXX").string();
        if (!ec && mkdtemp(path.data()))
        {
            path_ = path;
        }
    }
    ~PrivateFolder()
    {
        if (!path_.empty())
        {
            std::error_code ec;
            fs::remove_all(path_, ec);
        }
    }
    PrivateFolder(const PrivateFolder &) = delete;
    PrivateFolder &operator=(const PrivateFolder &) = delete;

    const fs::path &path() const { return path_; } // Empty if it couldn't be made

private:
    fs::path path_;
};
} // namespace

PlaylistChatResult RunPlaylistChat(const Playlist &playlist, const std::string &save_as, const std::string &theme,
                                   const std::function<bool()> &poll)
{
    PlaylistChatResult result;
    const PrivateFolder folder;
    const std::string current = (folder.path() / "current.m3u").string();
    if (folder.path().empty() || !playlist.saveToFile(current, PlaylistFormat::M3U))
    {
        result.problem = "Can't write the playlist to a temporary file";
        return result;
    }

    // The chat writes the name of the playlist file to play here
    const fs::path answer = folder.path() / "answer";
    std::vector<std::string> arguments = {"--tui", "--refine", current, "--for-player", answer.string(), "--theme", theme};
    if (!save_as.empty())
    {
        arguments.insert(arguments.end(), {"--save", save_as});
    }
    result.problem = RunProgram("vibe-playlist", arguments, poll);

    std::ifstream in(answer, std::ios::binary);
    const std::string file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (file.empty())
    {
        return result;
    }
    result.playlist = Playlist::fromFile(file);
    if (!result.playlist)
    {
        result.problem = "Can't read the playlist " + SafeText(file);
        return result;
    }
    result.playlist->extractAllMetadata();
    if (fs::path(file).parent_path() != folder.path())
    {
        result.saved_as = file;
    }
    return result;
}
