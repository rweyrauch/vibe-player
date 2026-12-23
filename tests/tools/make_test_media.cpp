/*
 * vibe-player
 * tests/tools/make_test_media.cpp
 *
 * Writes short silent WAV files with tags, for the tests. As a program:
 *   make-test-media OUT.wav DURATION_MS [TAG=VALUE ...]
 * for example
 *   make-test-media jazz1.wav 1000 TITLE="So What" ARTIST="Miles Davis" GENRE=Jazz DATE=1959
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "make_test_media.h"

#include <riff/wav/wavfile.h>
#include <tpropertymap.h>
#include <tstring.h>

#include <cstdint>
#include <fstream>
#include <iostream>
#include <vector>

namespace
{
void PutLE(std::ofstream &out, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++)
    {
        out.put(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}
} // namespace

bool WriteTestWav(const std::string &path, int duration_ms,
                  const std::map<std::string, std::string> &tags)
{
    constexpr uint32_t kSampleRate = 8000;
    constexpr uint16_t kChannels = 1;
    constexpr uint16_t kBitsPerSample = 16;
    const uint32_t frames = static_cast<uint32_t>(static_cast<uint64_t>(duration_ms) * kSampleRate / 1000);
    const uint32_t data_bytes = frames * kChannels * (kBitsPerSample / 8);

    {
        std::ofstream out(path, std::ios::binary);
        if (!out)
        {
            return false;
        }
        out.write("RIFF", 4);
        PutLE(out, 36 + data_bytes, 4);
        out.write("WAVE", 4);
        out.write("fmt ", 4);
        PutLE(out, 16, 4);                                          // fmt chunk size
        PutLE(out, 1, 2);                                           // PCM
        PutLE(out, kChannels, 2);
        PutLE(out, kSampleRate, 4);
        PutLE(out, kSampleRate * kChannels * (kBitsPerSample / 8), 4); // byte rate
        PutLE(out, kChannels * (kBitsPerSample / 8), 2);            // block align
        PutLE(out, kBitsPerSample, 2);
        out.write("data", 4);
        PutLE(out, data_bytes, 4);
        std::vector<char> silence(data_bytes, 0);
        out.write(silence.data(), static_cast<std::streamsize>(silence.size()));
        if (!out.flush())
        {
            return false;
        }
    }

    if (tags.empty())
    {
        return true;
    }

    TagLib::RIFF::WAV::File file(path.c_str());
    if (!file.isValid())
    {
        return false;
    }
    TagLib::PropertyMap properties;
    for (const auto &[key, value] : tags)
    {
        properties.insert(TagLib::String(key, TagLib::String::UTF8),
                          TagLib::StringList(TagLib::String(value, TagLib::String::UTF8)));
    }
    // ID3v2 holds everything, including LYRICS (as a USLT frame)
    file.ID3v2Tag()->setProperties(properties);
    return file.save();
}

#ifndef MAKE_TEST_MEDIA_NO_MAIN
int main(int argc, char *argv[])
{
    if (argc < 3)
    {
        std::cerr << "Usage: make-test-media OUT.wav DURATION_MS [TAG=VALUE ...]" << std::endl;
        return 2;
    }
    std::map<std::string, std::string> tags;
    for (int i = 3; i < argc; i++)
    {
        const std::string arg = argv[i];
        const size_t eq = arg.find('=');
        if (eq == std::string::npos || eq == 0)
        {
            std::cerr << "make-test-media: expected TAG=VALUE, got: " << arg << std::endl;
            return 2;
        }
        tags[arg.substr(0, eq)] = arg.substr(eq + 1);
    }
    int duration_ms = 0;
    try
    {
        duration_ms = std::stoi(argv[2]);
    }
    catch (const std::exception &)
    {
        duration_ms = -1;
    }
    if (duration_ms < 0)
    {
        std::cerr << "make-test-media: DURATION_MS must be a number of milliseconds" << std::endl;
        return 2;
    }
    if (!WriteTestWav(argv[1], duration_ms, tags))
    {
        std::cerr << "make-test-media: could not write " << argv[1] << std::endl;
        return 1;
    }
    return 0;
}
#endif
