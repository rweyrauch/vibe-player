/*
 * vibe-player
 * tests/unit/test_support.h
 *
 * Helpers shared by the unit tests: a temporary folder that removes itself,
 * and small file utilities.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef TEST_SUPPORT_H
#define TEST_SUPPORT_H

#include <filesystem>
#include <string>

// A new, empty folder under $TMPDIR (or /tmp), removed with its contents when
// the object goes out of scope.
class TempDir
{
public:
    TempDir();
    ~TempDir();
    TempDir(const TempDir &) = delete;
    TempDir &operator=(const TempDir &) = delete;

    const std::filesystem::path &path() const { return path_; }
    // path() / name, as a string
    std::string file(const std::string &name) const;

private:
    std::filesystem::path path_;
};

// Writes content to path (binary), creating parent folders. Fails the test on error.
void WriteFile(const std::string &path, const std::string &content);

// Reads a whole file. Fails the test on error.
std::string ReadFile(const std::string &path);

// Sets an environment variable for the life of the object, then restores it.
class ScopedEnv
{
public:
    ScopedEnv(const std::string &name, const std::string &value);
    ~ScopedEnv();
    ScopedEnv(const ScopedEnv &) = delete;
    ScopedEnv &operator=(const ScopedEnv &) = delete;

private:
    std::string name_;
    bool had_value_ = false;
    std::string old_value_;
};

#endif // TEST_SUPPORT_H
