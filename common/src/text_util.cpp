/*
 * vibe-player
 * common/src/text_util.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "text_util.h"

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
                if (c == 0xE0 && bytes[i + 1] < 0xA0)
                {
                    // Overlong encoding, skip
                    i++;
                }
                else if (c == 0xED && bytes[i + 1] > 0x9F)
                {
                    // U+D800 to U+DFFF (surrogates) are not characters, and strict
                    // decoders such as nlohmann::json reject them; skip
                    i++;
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
                if (c == 0xF0 && bytes[i + 1] < 0x90)
                {
                    // Overlong encoding, skip
                    i++;
                }
                else if (c == 0xF4 && bytes[i + 1] > 0x8F)
                {
                    // Out of valid Unicode range, skip
                    i++;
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
