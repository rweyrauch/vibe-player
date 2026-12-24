/*
 * vibe-player
 * list/src/reporter.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "reporter.h"

#include <iostream>
#include <utility>

Reporter::Reporter()
    : Reporter([](MessageKind kind, const std::string &text)
               {
                   const char *prefix = kind == MessageKind::Error     ? "Error: "
                                        : kind == MessageKind::Warning ? "Warning: "
                                                                       : "";
                   std::cerr << prefix << text << std::endl; })
{
}

Reporter::Reporter(Handler handler) : handler_(std::move(handler))
{
}
