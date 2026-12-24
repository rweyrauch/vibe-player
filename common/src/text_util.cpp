/*
 * vibe-player
 * common/src/text_util.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "text_util.h"

#include <cwchar>
#include <clocale>
#include <sstream>

// Removes invalid UTF-8 sequences and overlong encodings
std::string SanitizeUtf8(const std::string &input)
{
    std::string result;
    const unsigned char *bytes = reinterpret_cast<const unsigned char *>(input.data());
    size_t len = input.size();

    for (size_t i = 0; i < len;)
    {
        unsigned char c = bytes[i];

        // ASCII (single byte: 0x00-0x7F)
        if (c <= 0x7F)
        {
            result += static_cast<char>(c);
            i++;
        }
        // 2-byte sequence (0xC2-0xDF)
        // Note: 0xC0 and 0xC1 are invalid (overlong encodings)
        else if (c >= 0xC2 && c <= 0xDF)
        {
            if (i + 1 < len && (bytes[i + 1] & 0xC0) == 0x80)
            {
                result += static_cast<char>(bytes[i]);
                result += static_cast<char>(bytes[i + 1]);
                i += 2;
            }
            else
            {
                // Invalid sequence, skip
                i++;
            }
        }
        // 3-byte sequence (0xE0-0xEF)
        else if (c >= 0xE0 && c <= 0xEF)
        {
            if (i + 2 < len &&
                (bytes[i + 1] & 0xC0) == 0x80 &&
                (bytes[i + 2] & 0xC0) == 0x80)
            {

                // Check for overlong encodings and UTF-16 surrogates
                const bool overlong = c == 0xE0 && bytes[i + 1] < 0xA0;
                // U+D800 to U+DFFF are not characters, and strict decoders such
                // as nlohmann::json reject them
                const bool surrogate = c == 0xED && bytes[i + 1] > 0x9F;
                if (overlong || surrogate)
                {
                    i++; // skip
                }
                else
                {
                    result += static_cast<char>(bytes[i]);
                    result += static_cast<char>(bytes[i + 1]);
                    result += static_cast<char>(bytes[i + 2]);
                    i += 3;
                }
            }
            else
            {
                // Invalid sequence, skip
                i++;
            }
        }
        // 4-byte sequence (0xF0-0xF4)
        // Note: 0xF5-0xFF are invalid
        else if (c >= 0xF0 && c <= 0xF4)
        {
            if (i + 3 < len &&
                (bytes[i + 1] & 0xC0) == 0x80 &&
                (bytes[i + 2] & 0xC0) == 0x80 &&
                (bytes[i + 3] & 0xC0) == 0x80)
            {

                // Check for overlong encodings and out-of-range values
                const bool overlong = c == 0xF0 && bytes[i + 1] < 0x90;
                const bool out_of_range = c == 0xF4 && bytes[i + 1] > 0x8F; // past U+10FFFF
                if (overlong || out_of_range)
                {
                    i++; // skip
                }
                else
                {
                    result += static_cast<char>(bytes[i]);
                    result += static_cast<char>(bytes[i + 1]);
                    result += static_cast<char>(bytes[i + 2]);
                    result += static_cast<char>(bytes[i + 3]);
                    i += 4;
                }
            }
            else
            {
                // Invalid sequence, skip
                i++;
            }
        }
        // Invalid UTF-8 start byte (0x80-0xBF, 0xC0-0xC1, 0xF5-0xFF)
        else
        {
            // Skip invalid byte
            i++;
        }
    }

    return result;
}

std::string SafeText(const std::string &input)
{
    const std::string utf8 = SanitizeUtf8(input);
    std::string result;
    result.reserve(utf8.size());

    for (size_t i = 0; i < utf8.size(); i++)
    {
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        if (c == '\t' || c == '\n' || c == '\r')
        {
            result += ' ';
        }
        else if (c < 0x20 || c == 0x7F)
        {
            // C0 control or DEL: drop
        }
        else if (c == 0xC2 && i + 1 < utf8.size() &&
                 static_cast<unsigned char>(utf8[i + 1]) <= 0x9F)
        {
            // C1 control (U+0080 to U+009F), encoded as C2 80 to C2 9F: drop
            i++;
        }
        else
        {
            result += static_cast<char>(c);
        }
    }

    return result;
}

namespace
{
    // Decodes the code point starting at text[i] in valid UTF-8 and moves i past it
    char32_t NextCodePoint(const std::string &text, size_t &i)
    {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        char32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
        for (size_t k = 1; k < len && i + k < text.size(); ++k)
        {
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        }
        i += len;
        return cp;
    }

    // Used when no UTF-8 locale is installed, so wcwidth can't be asked
    int FallbackWidth(char32_t cp)
    {
        if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0))
            return 0;
        if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x200B && cp <= 0x200F) ||
            (cp >= 0xFE00 && cp <= 0xFE0F))
            return 0;
        if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
            (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
            (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
            (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) ||
            (cp >= 0x1F900 && cp <= 0x1F9FF) || (cp >= 0x20000 && cp <= 0x3FFFD))
            return 2;
        return 1;
    }

    // wcwidth answers for the calling thread's locale, so switch this thread
    // to a UTF-8 locale for the call, whatever locale the program set
    int CodePointWidth(char32_t cp)
    {
        static const locale_t utf8 = []
        {
            locale_t loc = newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
            if (loc == nullptr)
                loc = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", nullptr);
            return loc;
        }();
        if (utf8 == nullptr)
            return FallbackWidth(cp);

        const locale_t previous = uselocale(utf8);
        const int width = wcwidth(static_cast<wchar_t>(cp));
        uselocale(previous);
        // Control characters report -1; they take up no room
        return width < 0 ? 0 : width;
    }
}

size_t DisplayWidth(const std::string &text)
{
    const std::string valid = SanitizeUtf8(text);
    size_t width = 0;
    for (size_t i = 0; i < valid.size();)
    {
        width += CodePointWidth(NextCodePoint(valid, i));
    }
    return width;
}

std::string FitToColumns(const std::string &text, size_t max_columns, const std::string &ellipsis)
{
    std::string valid = SanitizeUtf8(text);
    if (DisplayWidth(valid) <= max_columns)
        return valid;

    const size_t ellipsis_width = DisplayWidth(ellipsis);
    const bool with_ellipsis = ellipsis_width <= max_columns;
    const size_t room = with_ellipsis ? max_columns - ellipsis_width : max_columns;

    // Keep whole characters, and the combining marks that follow them, while
    // they fit in the room left for the text
    size_t width = 0;
    size_t end = 0;
    for (size_t i = 0; i < valid.size();)
    {
        const size_t start = i;
        const int w = CodePointWidth(NextCodePoint(valid, i));
        if (width + w > room)
        {
            end = start;
            break;
        }
        width += w;
        end = i;
    }
    return valid.substr(0, end) + (with_ellipsis ? ellipsis : std::string());
}

std::string PadToColumns(const std::string &text, size_t columns, const std::string &ellipsis)
{
    std::string fitted = FitToColumns(text, columns, ellipsis);
    const size_t width = DisplayWidth(fitted);
    if (width < columns)
        fitted.append(columns - width, ' ');
    return fitted;
}

std::vector<std::string> WrapText(const std::string &text, size_t max_columns)
{
    std::vector<std::string> lines;
    if (max_columns == 0)
        return lines;

    std::istringstream paragraphs(SanitizeUtf8(text));
    std::string paragraph;
    while (std::getline(paragraphs, paragraph))
    {
        std::istringstream words(paragraph);
        std::string word, line;
        while (words >> word)
        {
            std::string longer = line;
            longer.append(line.empty() ? "" : " ").append(word);
            if (DisplayWidth(longer) <= max_columns)
            {
                line = longer;
                continue;
            }
            if (!line.empty())
                lines.push_back(line);
            // A word that is too long for a line is split
            while (DisplayWidth(word) > max_columns)
            {
                const std::string part = FitToColumns(word, max_columns, "");
                if (part.empty())
                    return lines; // Not even one wide character fits
                lines.push_back(part);
                word = word.substr(part.size());
            }
            line = word;
        }
        lines.push_back(line);
    }
    return lines;
}
