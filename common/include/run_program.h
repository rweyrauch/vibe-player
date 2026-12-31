/*
 * vibe-player
 * common/include/run_program.h
 *
 * Has another of these programs use the terminal for a while: the chat opens
 * tui-player this way, and tui-player the chat.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef RUN_PROGRAM_H
#define RUN_PROGRAM_H

#include <functional>
#include <string>
#include <vector>

// Runs the program until the user leaves it. Takes the one beside this program, or else
// the one on the PATH. Calls poll about 20 times a second, and ends the program once that
// returns false. Returns what went wrong, safe to print; empty if nothing did, and also
// if the user ended it with Ctrl-C. This program must not be ended by that itself.
std::string RunProgram(const std::string &name, const std::vector<std::string> &arguments,
                       const std::function<bool()> &poll);

#endif // RUN_PROGRAM_H
