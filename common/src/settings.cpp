/*
 * vibe-player
 * common/src/settings.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "settings.h"
#include "text_util.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>

namespace
{
// The settings of all programs: each ignores those that are only for another
constexpr std::array<std::string_view, 10> kNames = {"volume",   "even-volume", "repeat", "lyrics",  "lyrics-layout",
                                                    "spectrum", "blitter",     "theme",  "library", "ai-backend"};

std::string Trim(const std::string &text)
{
    constexpr const char *kSpace = " \t\r";
    const size_t begin = text.find_first_not_of(kSpace);
    return begin == std::string::npos ? "" : text.substr(begin, text.find_last_not_of(kSpace) - begin + 1);
}

std::string Lower(std::string text)
{
    std::ranges::transform(text, text.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return text;
}
} // namespace

std::string SettingsPath()
{
    const char *home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.config/vibe-player/settings.conf";
}

std::optional<Settings> Settings::parse(std::istream &in, std::string &error)
{
    Settings settings;
    std::string line;
    for (int number = 1; std::getline(in, line); ++number)
    {
        line = Trim(line.substr(0, line.find('#')));
        if (line.empty())
        {
            continue;
        }
        const size_t equals = line.find('=');
        const std::string name = Lower(Trim(line.substr(0, equals)));
        const std::string value = equals == std::string::npos ? "" : Trim(line.substr(equals + 1));
        if (name.empty() || value.empty())
        {
            error = "line " + std::to_string(number) + ": '" + SafeText(line) + "' is not a setting, such as volume = 40";
            return std::nullopt;
        }
        if (std::ranges::find(kNames, name) == kNames.end())
        {
            error = "line " + std::to_string(number) + ": there is no setting '" + SafeText(name) + "', only ";
            for (const std::string_view known : kNames)
            {
                error += (known == kNames.front() ? "" : known == kNames.back() ? " and " : ", ") + std::string(known);
            }
            return std::nullopt;
        }
        settings.values_[name] = value;
    }
    if (in.bad())
    {
        error = "it can't be read";
        return std::nullopt;
    }
    return settings;
}

std::optional<Settings> Settings::load(std::string &error)
{
    const std::string path = SettingsPath();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && !ec)
    {
        return Settings();
    }
    std::ifstream in(path);
    std::optional<Settings> settings;
    if (!in || std::filesystem::is_directory(path, ec))
    {
        error = "it can't be read";
    }
    else
    {
        settings = parse(in, error);
    }
    if (!settings)
    {
        error = SafeText(path) + ": " + error;
    }
    return settings;
}

OptionValue Settings::choose(const std::string &name, const std::optional<std::string> &given,
                             const std::string &default_value) const
{
    if (given)
    {
        return {*given, "--" + name};
    }
    const auto setting = values_.find(name);
    if (setting == values_.end())
    {
        return {default_value, "--" + name};
    }
    return {setting->second, name + " in " + SafeText(SettingsPath())};
}

std::string ExpandHome(const std::string &path)
{
    const char *home = std::getenv("HOME");
    return home && (path == "~" || path.starts_with("~/")) ? home + path.substr(1) : path;
}

std::optional<float> ParseVolume(const std::string &value)
{
    const char *end = value.data() + value.size();
    if (value.ends_with('%'))
    {
        --end;
    }
    int percent = -1;
    const auto [stop, problem] = std::from_chars(value.data(), end, percent);
    if (problem != std::errc() || stop != end || percent < 0 || percent > 100)
    {
        return std::nullopt;
    }
    return static_cast<float>(percent) / 100.0f;
}

std::optional<RepeatMode> ParseRepeat(const std::string &value)
{
    const std::string mode = Lower(value);
    if (mode == "off")
    {
        return RepeatMode::Off;
    }
    if (mode == "all")
    {
        return RepeatMode::All;
    }
    if (mode == "one")
    {
        return RepeatMode::One;
    }
    return std::nullopt;
}

std::optional<bool> ParseSwitch(const std::string &value)
{
    const std::string state = Lower(value);
    if (state == "on" || state == "yes" || state == "true")
    {
        return true;
    }
    if (state == "off" || state == "no" || state == "false")
    {
        return false;
    }
    return std::nullopt;
}
