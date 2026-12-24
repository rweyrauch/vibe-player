/*
 * vibe-player
 * tests/unit/test_api_usage.cpp
 *
 * Token counts and cost estimates of AI requests.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_chatgpt.h"
#include "ai_backend_claude.h"
#include "api_usage.h"

#include <gtest/gtest.h>

#include <string>

using json = nlohmann::json;

TEST(ApiUsage, ReadsClaudeResponses)
{
    const TokenUsage usage = ClaudeUsage(json::parse(R"({"usage": {"input_tokens": 100, "output_tokens": 20,
        "cache_creation_input_tokens": 30, "cache_read_input_tokens": 400}})"));
    EXPECT_EQ(usage.input, 100);
    EXPECT_EQ(usage.cache_write, 30);
    EXPECT_EQ(usage.cache_read, 400);
    EXPECT_EQ(usage.output, 20);
    EXPECT_EQ(usage.allInput(), 530);
}

TEST(ApiUsage, ReadsOpenAiResponses)
{
    // Here the input includes the cached tokens
    const TokenUsage usage = OpenAiUsage(json::parse(R"({"usage": {"input_tokens": 12000, "output_tokens": 50,
        "input_tokens_details": {"cached_tokens": 4000, "cache_write_tokens": 7000},
        "output_tokens_details": {"reasoning_tokens": 40}}})"));
    EXPECT_EQ(usage.input, 1000);
    EXPECT_EQ(usage.cache_read, 4000);
    EXPECT_EQ(usage.cache_write, 7000);
    EXPECT_EQ(usage.output, 50);
    EXPECT_EQ(usage.allInput(), 12000);
}

TEST(ApiUsage, ToleratesMissingAndOddValues)
{
    for (const char *text : {"{}", "[]", "null", R"({"usage": null})", R"({"usage": 5})",
                             R"({"usage": {"input_tokens": "many", "output_tokens": -3, "input_tokens_details": null}})"})
    {
        const json response = json::parse(text);
        EXPECT_EQ(ClaudeUsage(response).allInput() + ClaudeUsage(response).output, 0) << text;
        EXPECT_EQ(OpenAiUsage(response).allInput() + OpenAiUsage(response).output, 0) << text;
    }
}

TEST(EstimateCost, AddsUpEachKindOfToken)
{
    const TokenUsage million{1'000'000, 1'000'000, 1'000'000, 1'000'000};
    EXPECT_NEAR(EstimateCost("claude-opus-5-5", million).value(), 4.00 + 0.20 + 5.00 + 20.00, 1e-9);
    EXPECT_NEAR(EstimateCost("gpt-6.2-sol", {10'000, 0, 0, 1'000}).value(), 0.02 + 0.01, 1e-9);
}

TEST(EstimateCost, LongRequestsCostMore)
{
    EXPECT_NEAR(EstimateCost("claude-haiku-5-5", {100'000, 0, 0, 1'000}).value(), 0.0100 + 0.0005, 1e-9);
    // Cached tokens count towards the limit, and all of the request costs more
    EXPECT_NEAR(EstimateCost("claude-haiku-5-5", {100'000, 1'000, 0, 1'000}).value(), 0.0500 + 0.00005 + 0.0025, 1e-9);
    EXPECT_NEAR(EstimateCost("gpt-6.1-terra", {300'000, 0, 0, 1'000}).value(), 0.60 + 0.0075, 1e-9);
}

TEST(EstimateCost, KnowsEveryPresetAndNothingElse)
{
    const TokenUsage usage{1000, 0, 0, 1000};
    for (const auto model : {ClaudeModel::FAST, ClaudeModel::BALANCED, ClaudeModel::BEST})
        EXPECT_TRUE(EstimateCost(ClaudeBackend::getModelId(model), usage));
    for (const auto model : {ChatGPTModel::FAST, ChatGPTModel::BALANCED, ChatGPTModel::BEST})
        EXPECT_TRUE(EstimateCost(ChatGPTBackend::getModelId(model), usage));
    EXPECT_TRUE(EstimateCost("claude-haiku-4-5-20251001", usage)); // a dated version
    EXPECT_TRUE(EstimateCost("gpt-6.1-terra-2026-10-01", usage));
    for (const char *model : {"claude-opus-5-9", "gpt-6.1-terra-pro", "claude-opus", "", "gpt-6.1-terra-"})
        EXPECT_FALSE(EstimateCost(model, usage)) << model;
}

TEST(UsageMeter, AddsUpRequests)
{
    UsageMeter meter("claude-haiku-5-5");
    EXPECT_EQ(meter.summary(), "");
    meter.add({60'000, 0, 0, 1'000});
    meter.add({60'000, 5'000, 0, 234}); // together over the limit for long requests, but not each
    EXPECT_EQ(meter.summary(),
              "claude-haiku-5-5: 125,000 tokens in (5,000 from cache), 1,234 out, in 2 requests. "
              "Estimated cost: $0.0127 at December 2026 prices, which may have changed.");
}

TEST(UsageMeter, UnknownModelsShowTokensOnly)
{
    UsageMeter meter("my-model\x1b[31m");
    meter.add({999, 0, 0, 1});
    EXPECT_EQ(meter.summary(), "my-model[31m: 999 tokens in, 1 out, in 1 request. Cost unknown for this model.");
}

TEST(UsageMeter, LargeAndTinyAmounts)
{
    UsageMeter large("claude-opus-5-5");
    large.add({1'000'000, 0, 0, 0});
    EXPECT_NE(large.summary().find("1,000,000 tokens in, 0 out"), std::string::npos);
    EXPECT_NE(large.summary().find("cost: $4.00 at"), std::string::npos);
    UsageMeter tiny("claude-haiku-5-5");
    tiny.add({10, 0, 0, 1});
    EXPECT_NE(tiny.summary().find("cost: less than $0.0001 at"), std::string::npos);
}

TEST(Spending, AddsUpWhatIsKnown)
{
    Spending spending;
    EXPECT_EQ(spending.describe(), "nothing");
    spending.add(UsageMeter("claude-haiku-5-5")); // No request was answered
    EXPECT_EQ(spending.describe(), "nothing");
    UsageMeter known("claude-opus-5-5"), unknown("some-model");
    known.add({10'000, 0, 0, 1'000}); // $0.04 and $0.02
    unknown.add({10'000, 0, 0, 1'000});
    Spending only_unknown;
    only_unknown.add(unknown);
    EXPECT_EQ(only_unknown.describe(), "unknown");
    spending.add(known);
    EXPECT_EQ(spending.describe(), "about $0.0600");
    spending.add(known);
    EXPECT_EQ(spending.describe(), "about $0.12");
    spending.add(unknown);
    EXPECT_EQ(spending.describe(), "more than $0.12");
}
