/*
 * vibe-player
 * common/src/fold_text.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "fold_text.h"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <memory>

#include <unicase.h>
#include <unictype.h>
#include <uninorm.h>
#include <unistr.h>

std::string FoldText(const std::string &text)
{
    // Lower case for comparing, with accents split off as characters of their own
    size_t length = 0;
    const std::unique_ptr<uint8_t, decltype(&std::free)> folded(
        u8_casefold(reinterpret_cast<const uint8_t *>(text.data()), text.size(), nullptr, UNINORM_NFKD, nullptr, &length),
        &std::free);
    if (!folded)
    {
        return text;
    }
    std::string result;
    for (size_t i = 0; i < length;)
    {
        ucs4_t character = 0;
        const int bytes = u8_mbtouc(&character, folded.get() + i, length - i);
        const bool is_apostrophe = character == U'\'' || character == U'\u2019' || character == U'\u02BC';
        if (!is_apostrophe && !uc_is_general_category(character, UC_NON_SPACING_MARK))
        {
            result.append(reinterpret_cast<const char *>(folded.get()) + i, static_cast<size_t>(bytes));
        }
        i += static_cast<size_t>(bytes);
    }
    return result;
}

std::string FoldWords(const std::string &text)
{
    std::string words;
    for (const char ch : FoldText(text))
    {
        const auto c = static_cast<unsigned char>(ch);
        if (c >= 0x80 || std::isalnum(c))
        {
            words += words.empty() ? " " : "";
            words += ch;
        }
        else if (ch == '&')
        {
            words += words.ends_with(' ') ? "and " : " and "; // Simon & Garfunkel
        }
        else if (!words.empty() && !words.ends_with(' '))
        {
            words += ' ';
        }
    }
    if (!words.empty() && !words.ends_with(' '))
    {
        words += ' ';
    }
    return words;
}
