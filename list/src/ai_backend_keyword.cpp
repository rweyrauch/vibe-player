/*
 * vibe-player
 * list/src/ai_backend_keyword.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_keyword.h"
#include "similar_tracks.h"
#include "text_util.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cctype>
#include <sstream>
#include <map>

KeywordBackend::KeywordBackend() = default;

bool KeywordBackend::validate(std::string & /*error_message*/) const
{
    // Keyword backend doesn't require any external dependencies
    return true;
}

std::string KeywordBackend::normalizeText(const std::string &text) const
{
    std::string result;
    result.reserve(text.length());

    for (char ch : text)
    {
        // Bytes of multi-byte UTF-8 characters (0x80 and up) are kept, so names
        // like "Björk" stay one word. <cctype> needs the value as unsigned char.
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 0x80)
        {
            result += ch;
        }
        else if (std::isalnum(c) || std::isspace(c))
        {
            result += static_cast<char>(std::tolower(c));
        }
        else
        {
            result += ' ';
        }
    }

    return result;
}

std::set<std::string> KeywordBackend::extractKeywords(const std::string &text) const
{
    std::set<std::string> keywords;
    std::string normalized = normalizeText(text);
    std::istringstream stream(normalized);
    std::string word;

    // Words that are never worth matching
    static const std::set<std::string> stop_words = {
        "a", "an", "and", "are", "as", "at", "be", "by", "for", "from",
        "has", "he", "in", "is", "it", "its", "of", "on", "that", "the",
        "to", "was", "will", "with", "songs", "music", "tracks", "playlist"};

    // Words that are usually part of the asking ("play me some good jazz").
    // They only count when the prompt has nothing else to go by.
    static const std::set<std::string> filler_words = {
        "about", "all", "any", "best", "can", "give", "good", "great", "into", "just",
        "like", "lots", "make", "me", "more", "my", "only", "play", "playing", "please",
        "really", "some", "something", "song", "this", "track", "very", "want", "when",
        "while", "you", "your"};

    std::set<std::string> filler;
    while (stream >> word)
    {
        if (word.length() < 2 || stop_words.contains(word))
        {
            continue;
        }
        (filler_words.contains(word) ? filler : keywords).insert(word);
    }

    return keywords.empty() ? filler : keywords;
}

bool KeywordBackend::matchesYear(const std::string &keyword, const std::string &year) const
{
    if (year.empty())
        return false;

    // Direct year match
    if (keyword == year)
        return true;

    // Decade match with the century (e.g., "1980s" matches 1980-1989)
    if (keyword.length() == 5 && keyword.ends_with("0s") && year.length() == 4)
    {
        return keyword.compare(0, 3, year, 0, 3) == 0;
    }

    // Decade match (e.g., "80s" matches 1980-1989)
    if (keyword.length() == 3 && keyword[1] == '0' && keyword[2] == 's')
    {
        char decade = keyword[0];
        if (year.length() >= 3 && year[2] == decade)
        {
            return true;
        }
    }

    // Era keywords
    if (keyword == "recent" || keyword == "new" || keyword == "modern")
    {
        int y = std::stoi(year);
        return y >= 2015;
    }
    if (keyword == "classic" || keyword == "old" || keyword == "vintage")
    {
        int y = std::stoi(year);
        return y <= 1990;
    }

    return false;
}

namespace
{
// Whether normalized text contains the keyword. Two-letter keywords ("u2",
// "dj") have to match a whole word: as part of one they match almost anything.
bool ContainsKeyword(const std::string &text, const std::string &keyword)
{
    if (keyword.length() > 2)
    {
        return text.find(keyword) != std::string::npos;
    }
    std::istringstream words(text);
    std::string word;
    while (words >> word)
    {
        if (word == keyword)
        {
            return true;
        }
    }
    return false;
}
} // namespace

double KeywordBackend::scoreTrack(
    const TrackMetadata &track,
    const std::set<std::string> &keywords,
    std::string &reason) const
{
    double score = 0.0;
    std::vector<std::string> matches;

    // Normalize metadata fields
    std::string artist = normalizeText(track.artist.value_or(""));
    std::string title = normalizeText(track.title.value_or(""));
    std::string album = normalizeText(track.album.value_or(""));
    std::string genre = normalizeText(track.genre.value_or(""));
    std::string year = track.year.has_value() ? std::to_string(track.year.value()) : "";

    for (const auto &keyword : keywords)
    {
        // Artist match (highest weight)
        if (ContainsKeyword(artist, keyword))
        {
            score += 5.0;
            matches.push_back("artist:" + keyword);
        }

        // Genre match (high weight)
        if (ContainsKeyword(genre, keyword))
        {
            score += 4.0;
            matches.push_back("genre:" + keyword);
        }

        // Album match (medium weight)
        if (ContainsKeyword(album, keyword))
        {
            score += 2.0;
            matches.push_back("album:" + keyword);
        }

        // Title match (medium weight)
        if (ContainsKeyword(title, keyword))
        {
            score += 2.0;
            matches.push_back("title:" + keyword);
        }

        // Year match (medium weight)
        if (matchesYear(keyword, year))
        {
            score += 3.0;
            matches.push_back("year:" + keyword);
        }
    }

    // Build reason string
    if (!matches.empty())
    {
        reason = "Matched: ";
        for (size_t i = 0; i < matches.size() && i < 3; ++i)
        {
            if (i > 0)
                reason += ", ";
            reason += matches[i];
        }
        if (matches.size() > 3)
        {
            reason += "...";
        }
    }

    return score;
}

std::optional<std::vector<std::string>> KeywordBackend::generateLike(
    const TrackMetadata &like,
    const std::string &user_prompt,
    const std::vector<TrackMetadata> &library_metadata) const
{
    if (!HasTagsToCompare(like))
    {
        reporter_.error(SafeText(like.filename) +
                        " has no artist or genre tag, which the keyword backend needs to find similar songs");
        return std::nullopt;
    }

    // Words in the prompt move the tracks they match up
    const std::set<std::string> keywords = extractKeywords(user_prompt);
    const size_t max_per_artist = variety_.max_per_artist > 0 ? variety_.max_per_artist : 3;
    const std::vector<size_t> tracks =
        SimilarTracks(like, library_metadata, maxResults(), max_per_artist, [&](const TrackMetadata &track)
                      {
                          std::string reason;
                          return scoreTrack(track, keywords, reason);
                      });
    if (tracks.empty())
    {
        reporter_.error("No tracks with a similar genre or the same artist");
        return std::nullopt;
    }

    std::vector<std::string> result;
    result.reserve(tracks.size());
    for (const size_t index : tracks)
    {
        result.push_back(std::to_string(index));
    }
    spdlog::info("Found {} similar tracks", result.size());
    return result;
}

std::optional<std::vector<std::string>> KeywordBackend::generate(
    const std::string &user_prompt,
    const std::vector<TrackMetadata> &library_metadata,
    StreamCallback /*stream_callback*/,
    bool verbose,
    const TrackMetadata *like)
{
    if (library_metadata.empty())
    {
        reporter_.error("No tracks in library");
        return std::nullopt;
    }

    spdlog::info("Keyword Backend: Generating playlist for prompt: '{}'", user_prompt);
    spdlog::info("Library size: {} tracks", library_metadata.size());

    if (like)
    {
        return generateLike(*like, user_prompt, library_metadata);
    }

    // Extract keywords from prompt
    auto keywords = extractKeywords(user_prompt);

    if (keywords.empty())
    {
        reporter_.error("No keywords found in prompt");
        return std::nullopt;
    }

    if (verbose)
    {
        std::string text = "Extracted keywords:";
        for (const auto &kw : keywords)
        {
            text += " " + SafeText(kw);
        }
        reporter_.info(text);
    }

    spdlog::debug("Keywords: {}", [&keywords]()
                  {
        std::string s;
        for (const auto& kw : keywords) {
            if (!s.empty()) s += ", ";
            s += kw;
        }
        return s; }());

    // Score all tracks
    std::vector<TrackScore> scored_tracks;
    scored_tracks.reserve(library_metadata.size());

    for (size_t i = 0; i < library_metadata.size(); ++i)
    {
        std::string reason;
        double score = scoreTrack(library_metadata[i], keywords, reason);

        if (score > min_score_)
        {
            scored_tracks.push_back({i, score, reason});
        }
    }

    if (scored_tracks.empty())
    {
        reporter_.error("No tracks matched the keywords");
        return std::nullopt;
    }

    // Sort by score (descending)
    // Stable, so tracks with equal scores keep their library order
    std::stable_sort(scored_tracks.begin(), scored_tracks.end(),
              [](const TrackScore &a, const TrackScore &b)
              {
                  return a.score > b.score;
              });

    // Leave out what is over the limit per artist first, to make room for others
    ArtistLimit limit(variety_.max_per_artist);
    std::erase_if(scored_tracks, [&](const TrackScore &scored)
                  {
                      const TrackMetadata &track = library_metadata[scored.index];
                      if (!limit.allows(track))
                      {
                          return true;
                      }
                      limit.add(track);
                      return false;
                  });

    // Limit to max_results
    if (scored_tracks.size() > maxResults())
    {
        scored_tracks.resize(maxResults());
    }

    if (verbose)
    {
        std::ostringstream text;
        text << "\nTop matches:\n";
        for (size_t i = 0; i < std::min(size_t(10), scored_tracks.size()); ++i)
        {
            const auto &ts = scored_tracks[i];
            const auto &track = library_metadata[ts.index];
            text << "  " << (i + 1) << ". "
                 << SafeText(track.artist.value_or("Unknown")) << " - "
                 << SafeText(track.title.value_or("Unknown"))
                 << " (score: " << ts.score << ") [" << SafeText(ts.reason) << "]\n";
        }
        reporter_.info(text.str());
    }

    // Convert to result format
    std::vector<std::string> result;
    result.reserve(scored_tracks.size());

    for (const auto &ts : scored_tracks)
    {
        result.push_back(std::to_string(ts.index));
        if (want_reasons_)
        {
            reasons_[ts.index] = ts.reason;
        }
    }

    spdlog::info("Successfully generated playlist with {} tracks", result.size());

    return result;
}
