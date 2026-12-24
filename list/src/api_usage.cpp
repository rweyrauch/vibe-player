/*
 * vibe-player
 * list/src/api_usage.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "api_usage.h"
#include "text_util.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <string_view>
#include <utility>

#include <spdlog/spdlog.h>

using json = nlohmann::json;

namespace
{
    // US dollars per million tokens. A request with more than long_above tokens of
    // input costs more: all its input times long_input, its output times long_output.
    struct Price
    {
        std::string_view model;
        double input;
        double cache_write;
        double cache_read;
        double output;
        int64_t long_above = INT64_MAX;
        double long_input = 1.0;
        double long_output = 1.0;
    };

    // When changing prices, also change the date, which is shown with the estimate.
    // https://platform.claude.com/docs/en/about-claude/pricing
    // https://developers.openai.com/api/docs/pricing
    constexpr const char *kPricesFrom = "December 2026";
    constexpr std::array kPrices = {
        Price{"claude-haiku-5-5", 0.10, 0.125, 0.01, 0.50, 100'000, 5.0, 5.0},
        Price{"claude-haiku-4-5", 1.00, 1.25, 0.10, 5.00},
        Price{"claude-sonnet-5-6", 2.00, 2.50, 0.10, 10.00},
        Price{"claude-sonnet-5-5", 2.00, 2.50, 0.10, 10.00},
        Price{"claude-sonnet-5", 2.00, 2.50, 0.20, 10.00},
        Price{"claude-sonnet-4-6", 3.00, 3.75, 0.30, 15.00},
        Price{"claude-opus-5-6", 4.00, 5.00, 0.20, 20.00},
        Price{"claude-opus-5-5", 4.00, 5.00, 0.20, 20.00},
        Price{"claude-opus-5", 5.00, 6.25, 0.50, 25.00},
        Price{"claude-opus-4-8", 5.00, 6.25, 0.50, 25.00},
        Price{"claude-opus-4-7", 5.00, 6.25, 0.50, 25.00},
        Price{"claude-opus-4-6", 5.00, 6.25, 0.50, 25.00},
        Price{"claude-fable-5-2", 8.00, 10.00, 0.20, 40.00},
        Price{"claude-fable-5-1", 10.00, 12.50, 0.25, 50.00},
        Price{"claude-fable-5", 10.00, 12.50, 1.00, 50.00},
        Price{"gpt-6.1-terra", 1.00, 1.25, 0.05, 5.00, 272'000, 2.0, 1.5},
        Price{"gpt-6.2-sol", 2.00, 2.50, 0.10, 10.00, 272'000, 2.0, 1.5},
        Price{"gpt-6.3-astra", 8.00, 10.00, 0.40, 40.00, 272'000, 2.0, 1.5},
    };

    // Whether text is "-20261031" or "-2026-10-31", which names a version of a model
    bool IsDateSuffix(std::string_view text)
    {
        const auto digits = std::ranges::count_if(text, [](unsigned char c) { return std::isdigit(c) != 0; });
        const auto dashes = std::ranges::count(text, '-');
        return text.starts_with('-') && digits == 8 && ((text.size() == 9 && dashes == 1) || (text.size() == 11 && dashes == 3));
    }

    const Price *FindPrice(std::string_view model)
    {
        const auto *found = std::ranges::find_if(kPrices, [&](const Price &price)
                                                 { return model == price.model ||
                                                          (model.starts_with(price.model) &&
                                                           IsDateSuffix(model.substr(price.model.size()))); });
        return found == kPrices.end() ? nullptr : found;
    }

    int64_t Count(const json &object, const char *name)
    {
        if (!object.is_object() || !object.contains(name) || !object[name].is_number_integer())
        {
            return 0;
        }
        return std::max<int64_t>(0, object[name].get<int64_t>());
    }

    // The usage object, or null
    json Usage(const json &response)
    {
        return response.is_object() && response.contains("usage") ? response["usage"] : json();
    }

    // 1234567 as "1,234,567"
    std::string WithCommas(int64_t number)
    {
        std::string text = std::to_string(number);
        for (size_t i = text.size(); i > 3;)
        {
            i -= 3;
            text.insert(i, ",");
        }
        return text;
    }

    std::string Dollars(double amount)
    {
        if (amount < 0.0001)
        {
            return "less than $0.0001";
        }
        std::ostringstream out;
        out << "$" << std::fixed << std::setprecision(amount < 0.10 ? 4 : 2) << amount;
        return out.str();
    }
} // namespace

TokenUsage ClaudeUsage(const json &response)
{
    const json usage = Usage(response);
    return {Count(usage, "input_tokens"), Count(usage, "cache_read_input_tokens"),
            Count(usage, "cache_creation_input_tokens"), Count(usage, "output_tokens")};
}

TokenUsage OpenAiUsage(const json &response)
{
    const json usage = Usage(response);
    const json details = usage.is_object() && usage.contains("input_tokens_details") ? usage["input_tokens_details"] : json();
    TokenUsage result;
    result.cache_read = Count(details, "cached_tokens");
    result.cache_write = Count(details, "cache_write_tokens");
    // Unlike Claude's, this count includes the cached tokens
    result.input = std::max<int64_t>(0, Count(usage, "input_tokens") - result.cache_read - result.cache_write);
    result.output = Count(usage, "output_tokens");
    return result;
}

std::optional<double> EstimateCost(const std::string &model, const TokenUsage &usage)
{
    const Price *price = FindPrice(model);
    if (!price)
    {
        return std::nullopt;
    }
    double input = static_cast<double>(usage.input) * price->input +
                   static_cast<double>(usage.cache_read) * price->cache_read +
                   static_cast<double>(usage.cache_write) * price->cache_write;
    double output = static_cast<double>(usage.output) * price->output;
    if (usage.allInput() > price->long_above)
    {
        input *= price->long_input;
        output *= price->long_output;
    }
    return (input + output) / 1e6;
}

UsageMeter::UsageMeter(std::string model)
    : model_(std::move(model))
{
}

void UsageMeter::add(const TokenUsage &usage)
{
    ++requests_;
    total_.input += usage.input;
    total_.cache_read += usage.cache_read;
    total_.cache_write += usage.cache_write;
    total_.output += usage.output;

    const std::optional<double> cost = EstimateCost(model_, usage);
    cost_ = cost_ && cost ? std::optional(*cost_ + *cost) : std::nullopt;
}

std::string UsageMeter::summary() const
{
    if (!used())
    {
        return "";
    }
    std::ostringstream out;
    out << SafeText(model_) << ": " << WithCommas(total_.allInput()) << " tokens in";
    if (total_.cache_read > 0)
    {
        out << " (" << WithCommas(total_.cache_read) << " from cache)";
    }
    out << ", " << WithCommas(total_.output) << " out, in " << requests_ << (requests_ == 1 ? " request. " : " requests. ");
    if (cost_)
    {
        out << "Estimated cost: " << Dollars(*cost_) << " at " << kPricesFrom << " prices, which may have changed.";
    }
    else
    {
        out << "Cost unknown for this model.";
    }
    return out.str();
}

void UsageMeter::report(const Reporter &reporter) const
{
    const std::string text = summary();
    if (!text.empty())
    {
        spdlog::info("{}", text);
        reporter.info(text);
    }
}

void Spending::add(const UsageMeter &meter)
{
    if (!meter.used())
    {
        return;
    }
    const std::optional<double> cost = meter.cost();
    dollars_ += cost.value_or(0.0);
    (cost ? some_known_ : some_unknown_) = true;
}

void Spending::add(const Spending &other)
{
    dollars_ += other.dollars_;
    some_known_ = some_known_ || other.some_known_;
    some_unknown_ = some_unknown_ || other.some_unknown_;
}

std::string Spending::describe() const
{
    if (!some_known_)
    {
        return some_unknown_ ? "unknown" : "nothing";
    }
    return some_unknown_ ? "more than " + Dollars(dollars_) :
           dollars_ < 0.0001 ? Dollars(dollars_) : "about " + Dollars(dollars_);
}
