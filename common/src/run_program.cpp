/*
 * vibe-player
 * common/src/run_program.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "run_program.h"
#include "text_util.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <system_error>
#include <thread>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
// The error message in what a program wrote, on one line
std::string ErrorIn(std::string text)
{
    // Messages about its progress can come first
    const std::string prefix = "Error: ";
    if (const size_t error = ("\n" + text).find("\n" + prefix); error != std::string::npos)
    {
        text = text.substr(error + prefix.size());
    }
    text = SafeText(text);
    const size_t end = text.find_last_not_of(' ');
    return end == std::string::npos ? "" : text.substr(0, end + 1);
}
} // namespace

std::string RunProgram(const std::string &name, const std::vector<std::string> &arguments,
                       const std::function<bool()> &poll)
{
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    const std::filesystem::path beside = self.parent_path() / name;
    const std::string program = !ec && std::filesystem::exists(beside, ec) ? beside.string() : name;

    // Its error messages would be gone as soon as this program is back on the screen
    const std::unique_ptr<FILE, int (*)(FILE *)> errors(std::tmpfile(), &std::fclose);

    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    if (errors)
    {
        posix_spawn_file_actions_adddup2(&files, fileno(errors.get()), STDERR_FILENO);
    }
    std::vector<std::string> texts = {program};
    texts.insert(texts.end(), arguments.begin(), arguments.end());
    std::vector<char *> argv;
    argv.reserve(texts.size() + 1);
    for (std::string &text : texts)
    {
        argv.push_back(text.data());
    }
    argv.push_back(nullptr);
    pid_t child = 0;
    const int problem = posix_spawnp(&child, program.c_str(), &files, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    if (problem == ENOENT)
    {
        return name + " isn't installed: it is neither beside this program nor on the PATH";
    }
    if (problem != 0)
    {
        return "Can't start " + name + ": " + std::strerror(problem); // NOLINT(concurrency-mt-unsafe)
    }

    int status = 0;
    bool told = false;
    // Not waiting inside waitpid, as there is something to do meanwhile
    pid_t ended = 0;
    while ((ended = waitpid(child, &status, WNOHANG)) == 0 || (ended < 0 && errno == EINTR))
    {
        if (!told && !poll())
        {
            kill(child, SIGTERM);
            told = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (told || (WIFEXITED(status) && WEXITSTATUS(status) == 0) || (WIFSIGNALED(status) && WTERMSIG(status) == SIGINT))
    {
        return "";
    }

    std::string text;
    if (errors && std::fseek(errors.get(), 0, SEEK_SET) == 0)
    {
        std::array<char, 1000> buffer = {};
        text = ErrorIn(std::string(buffer.data(), std::fread(buffer.data(), 1, buffer.size(), errors.get())));
    }
    return name + " ended with an error" + (text.empty() ? "" : ": " + text);
}
