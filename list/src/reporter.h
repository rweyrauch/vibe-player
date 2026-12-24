/*
 * vibe-player
 * list/src/reporter.h
 *
 * How the code that makes playlists tells the user something.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef REPORTER_H
#define REPORTER_H

#include <functional>
#include <string>

enum class MessageKind
{
    Info,
    Warning,
    Error
};

// Passes messages on to the program, which knows how to show them. By default they
// go to stderr, with "Error: " or "Warning: " in front. The messages come from the
// thread that does the work, are safe to print and can have several lines.
class Reporter
{
public:
    using Handler = std::function<void(MessageKind, const std::string &)>;

    Reporter();
    explicit Reporter(Handler handler);

    void info(const std::string &text) const { handler_(MessageKind::Info, text); }
    void warning(const std::string &text) const { handler_(MessageKind::Warning, text); }
    void error(const std::string &text) const { handler_(MessageKind::Error, text); }

private:
    Handler handler_;
};

#endif // REPORTER_H
