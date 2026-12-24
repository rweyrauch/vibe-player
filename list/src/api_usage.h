/*
 * vibe-player
 * list/src/api_usage.h
 *
 * Counts the tokens that Claude and ChatGPT requests use, and estimates what
 * they cost.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef API_USAGE_H
#define API_USAGE_H

#include "reporter.h"

#include <cstdint>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

// Tokens of one request, by how they are charged. The three kinds of input don't overlap.
struct TokenUsage
{
    int64_t input = 0;
    int64_t cache_read = 0;
    int64_t cache_write = 0;
    int64_t output = 0; // includes thinking

    int64_t allInput() const { return input + cache_read + cache_write; }
};

// Read the "usage" of a response. Whatever is missing counts as 0.
TokenUsage ClaudeUsage(const nlohmann::json &response);
TokenUsage OpenAiUsage(const nlohmann::json &response);

// The estimated cost of one request in US dollars, or nothing if the model's
// prices aren't known. Price each request on its own: long ones cost more.
std::optional<double> EstimateCost(const std::string &model, const TokenUsage &usage);

// Adds up the requests made for one playlist
class UsageMeter
{
public:
    explicit UsageMeter(std::string model);

    void add(const TokenUsage &usage);

    // One line for the user; empty if no request was answered
    std::string summary() const;

    bool used() const { return total_.allInput() + total_.output > 0; }
    std::optional<double> cost() const { return cost_; }

    // Reports the summary, if there is one
    void report(const Reporter &reporter) const;

private:
    std::string model_;
    int requests_ = 0;
    TokenUsage total_;
    std::optional<double> cost_ = 0.0; // nothing if the prices aren't known
};

// What several playlists cost together
class Spending
{
public:
    void add(const UsageMeter &meter);
    void add(const Spending &other);

    // For the user, such as "about $0.0123", "more than $0.0123" if the prices of
    // some requests aren't known, or "unknown"
    std::string describe() const;

private:
    double dollars_ = 0.0;
    bool some_known_ = false;
    bool some_unknown_ = false;
};

#endif // API_USAGE_H
