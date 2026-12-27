/*
 * vibe-player
 * common/include/settings.h
 *
 * The settings file, which has the user's usual options. Options on the command line
 * go before it. Most are for the players; vibe-playlist uses the library, the AI
 * backend and, for its chat, the theme.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef SETTINGS_H
#define SETTINGS_H

#include <istream>
#include <map>
#include <optional>
#include <string>

#include "playback.h"

// A value in use, and where it came from, for error messages: "--theme" or
// "theme in /home/me/.config/vibe-player/settings.conf"
struct OptionValue
{
    std::string value;
    std::string source;
};

// The file has a "name = value" on each line. Names are those of the long
// options. # starts a comment.
class Settings
{
public:
    // Both return nothing, with the reason in error, if there is a mistake
    static std::optional<Settings> parse(std::istream &in, std::string &error);
    // Reads the file at SettingsPath(). Without one, there are no settings.
    static std::optional<Settings> load(std::string &error);

    // What to use for an option: what was given on the command line, or else in
    // the file, or else the default
    OptionValue choose(const std::string &name, const std::optional<std::string> &given,
                       const std::string &default_value) const;

private:
    std::map<std::string, std::string> values_;
};

// ~/.config/vibe-player/settings.conf
std::string SettingsPath();

// A path with "~" at the start as one in the home folder, as no shell does that for
// a settings file
std::string ExpandHome(const std::string &path);

// "40" or "40%" as 0.4; nullopt unless it is a whole number from 0 to 100
std::optional<float> ParseVolume(const std::string &value);
// "off", "all" or "one"
std::optional<RepeatMode> ParseRepeat(const std::string &value);
// "on", "yes" and "true", or "off", "no" and "false"
std::optional<bool> ParseSwitch(const std::string &value);

#endif // SETTINGS_H
