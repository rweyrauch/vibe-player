/*
 * vibe-player
 * list/src/run_player.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "run_player.h"
#include "text_util.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <system_error>
#include <thread>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

std::string RunPlayer(const std::string &playlist_file, const volatile sig_atomic_t &stop)
{
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    const std::filesystem::path beside = self.parent_path() / "tui-player";
    std::string program = !ec && std::filesystem::exists(beside, ec) ? beside.string() : "tui-player";

    // Its error messages would be gone as soon as the chat is back on the screen
    const std::unique_ptr<FILE, int (*)(FILE *)> errors(std::tmpfile(), &std::fclose);

    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    if (errors)
    {
        posix_spawn_file_actions_adddup2(&files, fileno(errors.get()), STDERR_FILENO);
    }
    std::string file = playlist_file;
    const std::array<char *, 3> arguments = {program.data(), file.data(), nullptr};
    pid_t child = 0;
    const int problem = posix_spawnp(&child, program.c_str(), &files, nullptr, arguments.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    if (problem == ENOENT)
    {
        return "tui-player isn't installed: it is neither beside vibe-playlist nor on the PATH";
    }
    if (problem != 0)
    {
        return std::string("Can't start tui-player: ") + std::strerror(problem); // NOLINT(concurrency-mt-unsafe)
    }

    int status = 0;
    bool told = false;
    // Not waiting inside waitpid, as a signal wouldn't end that
    pid_t ended = 0;
    while ((ended = waitpid(child, &status, WNOHANG)) == 0 || (ended < 0 && errno == EINTR))
    {
        if (stop && !told)
        {
            kill(child, SIGTERM);
            told = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (told || (WIFEXITED(status) && WEXITSTATUS(status) == 0))
    {
        return "";
    }

    std::string text;
    if (errors && std::fseek(errors.get(), 0, SEEK_SET) == 0)
    {
        std::array<char, 1000> buffer = {};
        text = SafeText(std::string(buffer.data(), std::fread(buffer.data(), 1, buffer.size(), errors.get())));
    }
    if (const std::string prefix = "Error: "; text.starts_with(prefix))
    {
        text = text.substr(prefix.size());
    }
    return "tui-player ended with an error" + (text.empty() ? "" : ": " + text);
}
