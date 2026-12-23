/*
 * vibe-player
 * tests/unit/test_support.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "test_support.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

TempDir::TempDir()
{
    const char *tmp = std::getenv("TMPDIR");
    std::string pattern = std::string(tmp && *tmp ? tmp : "/tmp") + "/vibe-player-test.XXXXXX";
    std::vector<char> buf(pattern.begin(), pattern.end());
    buf.push_back('\0');
    if (!mkdtemp(buf.data()))
    {
        ADD_FAILURE() << "mkdtemp failed for " << pattern;
        return;
    }
    path_ = buf.data();
}

TempDir::~TempDir()
{
    if (!path_.empty())
    {
        std::error_code ec;
        // Make everything writable again first, in case a test removed permissions
        for (auto it = fs::recursive_directory_iterator(path_, ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec))
        {
            fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, ec);
        }
        fs::remove_all(path_, ec);
    }
}

std::string TempDir::file(const std::string &name) const
{
    return (path_ / name).string();
}

void WriteFile(const std::string &path, const std::string &content)
{
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    ASSERT_TRUE(out.is_open()) << "could not write " << path;
    out << content;
    ASSERT_TRUE(out.flush()) << "could not write " << path;
}

std::string ReadFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    EXPECT_TRUE(in.is_open()) << "could not read " << path;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

ScopedEnv::ScopedEnv(const std::string &name, const std::string &value) : name_(name)
{
    if (const char *old = std::getenv(name.c_str()))
    {
        had_value_ = true;
        old_value_ = old;
    }
    setenv(name.c_str(), value.c_str(), 1);
}

ScopedEnv::~ScopedEnv()
{
    if (had_value_)
        setenv(name_.c_str(), old_value_.c_str(), 1);
    else
        unsetenv(name_.c_str());
}

#include <spdlog/spdlog.h>

namespace
{
// Keeps the code under test from logging to the console while tests run
class QuietLogs : public ::testing::Environment
{
public:
    void SetUp() override { spdlog::set_level(spdlog::level::off); }
};
const auto *const quiet_logs = ::testing::AddGlobalTestEnvironment(new QuietLogs);
} // namespace
