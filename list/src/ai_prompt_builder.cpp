/*
 * vibe-player
 * list/src/ai_prompt_builder.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_prompt_builder.h"
#include "library_tools.h"
#include "similar_tracks.h"
#include "text_util.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <sstream>
#include <nlohmann/json.hpp>
#include <random>
#include <unordered_set>
#include <cctype>
#include <cstdint>
#include <spdlog/spdlog.h>

using json = nlohmann::json;

std::string AIPromptBuilder::toolSearchInstructions(bool reasons)
{
    const std::string instructions =
        "You build playlists from the user's own music library. You can only see the library through "
        "the search tools. Each search result lists tracks with their library index, and the playlist "
        "you return is a list of those indices.\n\n"
        "A good playlist feels curated rather than like a dump of search results. It matches the mood "
        "and intent of the request, not just its literal words: \"chill\" describes a mood, not a genre. "
        "It spreads across artists and albums, so the same artist rarely plays more than three or four "
        "times in a row, unless the user asked for one artist. It has some flow in energy and era, and it "
        "is ordered the way it should play. Broad requests such as \"rock\" should range across subgenres "
        "and decades; narrow ones such as \"Beatles\" can go deep into one catalog, including less obvious "
        "tracks. If the user names a length or track count, follow it; otherwise aim for 15 to 40 tracks, "
        "fewer for narrow requests and more for broad ones.\n\n"
        "Tags in personal libraries are often missing or inconsistent, so a single genre or year search "
        "can miss tracks that fit. Use what you know about artists and music to search from several "
        "angles, such as related artists, alternate genre names, and title keywords. Only include indices "
        "that appeared in your search results, or in the current playlist if the user gives you one. If the library has little that fits, return the best "
        "matches you found, even if the list is short.\n\n"
        "When you are done searching, reply with the playlist as a JSON object of the form ";
    if (!reasons)
    {
        return instructions + "{\"tracks\": [index, index, ...]}, with the indices in play order.";
    }
    return instructions +
        "{\"tracks\": [{\"index\": index, \"reason\": \"...\"}, ...]}, in play order. The reason tells the user in "
        "at most 12 words why you chose this song for this request, such as \"Slow brushed drums, sets a calm "
        "opening\". Say something about the song itself, and only what you are sure of. Leave the reason empty (\"\") "
        "for tracks that you keep from the current playlist, and for all tracks if there are more than 100.";
}

namespace
{
    // What the song's tags say, one per line
    std::string describeTrack(const TrackMetadata &track)
    {
        std::ostringstream out;
        out << "Title: " << SafeText(track.title ? *track.title : track.filename) << "\n";
        if (track.artist)
            out << "Artist: " << SafeText(*track.artist) << "\n";
        if (track.album)
            out << "Album: " << SafeText(*track.album) << "\n";
        if (track.genre)
            out << "Genre: " << SafeText(*track.genre) << "\n";
        if (track.year)
            out << "Year: " << *track.year << "\n";
        return out.str();
    }

    constexpr const char *kLikeAdvice =
        "Go by its style, mood, energy and era, and include other artists, not only its own. "
        "The playlist will already start with this song, so leave it out.";

    // The program cuts the playlist to the exact length
    std::string askForTracks(size_t count, const std::string &noun)
    {
        return "Choose " + std::to_string(count) + " " + noun +
               ", even if the request names another number. The playlist is cut to length afterwards, "
               "so the last few may be left out.";
    }

    constexpr const char *kRefineAdvice =
        "Change only what the request calls for. Keep the tracks that still fit, in their order, and replace "
        "those that don't with others from the library. ";

    constexpr const char *kKeepLength = "Unless the request says otherwise, keep it about as long as it is now.";

    // Empty without rules
    std::string askForVariety(const VarietyRules &rules, const std::string &noun)
    {
        std::string text;
        if (rules.max_per_artist > 0)
            text = "Choose at most " + std::to_string(rules.max_per_artist) + " " + noun +
                   (rules.max_per_artist == 1 ? "" : "s") + " by the same artist.";
        if (rules.spread_artists)
            text += (text.empty() ? "" : " ") + ("Don't put two " + noun + "s in a row by the same artist.");
        return text;
    }
}

std::string AIPromptBuilder::toolSearchUserMessage(const std::string &user_request, size_t library_size,
                                                   const TrackMetadata *like, size_t track_count,
                                                   const VarietyRules &variety)
{
    std::ostringstream msg;
    std::string rules = track_count > 0 ? "\n\n" + askForTracks(track_count, "tracks") : "";
    if (const std::string asked = askForVariety(variety, "track"); !asked.empty())
        rules += "\n\n" + asked;
    if (like)
    {
        msg << "My library has " << library_size << " tracks. Make me a playlist of more songs like this one:\n\n"
            << "<song>\n"
            << describeTrack(*like)
            << "</song>\n\n"
            << kLikeAdvice;
        if (!user_request.empty())
        {
            msg << " I also have this request:\n\n"
                << "<request>\n"
                << user_request << "\n"
                << "</request>";
        }
        msg << rules;
        return msg.str();
    }
    msg << "My library has " << library_size << " tracks. Make me a playlist for this request:\n\n"
        << "<request>\n"
        << user_request << "\n"
        << "</request>" << rules;
    return msg.str();
}

std::string AIPromptBuilder::toolSearchRefineMessage(const std::string &user_request,
                                                     const std::vector<TrackMetadata> &library,
                                                     const std::vector<size_t> &current,
                                                     const std::vector<size_t> &pinned, size_t track_count,
                                                     const VarietyRules &variety)
{
    std::ostringstream msg;
    msg << "My library has " << library.size() << " tracks. This is my current playlist, in play order, with the "
        << "library index of each track:\n\n<playlist>\n";
    for (const size_t index : current)
    {
        json track = LibraryTools::trackJson(index, library[index]);
        if (std::ranges::find(pinned, index) != pinned.end())
            track["pinned"] = true;
        msg << track.dump() << "\n";
    }
    msg << "</playlist>\n\nChange it for this request:\n\n"
        << "<request>\n"
        << user_request << "\n"
        << "</request>\n\n"
        << kRefineAdvice << (track_count > 0 ? askForTracks(track_count, "tracks") : kKeepLength);
    if (const std::string asked = askForVariety(variety, "track"); !asked.empty())
        msg << "\n\n" << asked;
    if (!pinned.empty())
        msg << "\n\nKeep every track that is marked as pinned.";
    msg << "\n\nReply with the whole new playlist, including the tracks you keep.";
    return msg.str();
}

json AIPromptBuilder::playlistSchema(bool reasons)
{
    json track = {{"type", "integer"}};
    if (reasons)
    {
        track = {
            {"type", "object"},
            {"properties", {
                {"index", {{"type", "integer"}, {"description", "Library index of the track"}}},
                {"reason", {{"type", "string"}, {"description", "Why it was chosen, in at most 12 words, or empty"}}}}},
            {"required", json::array({"index", "reason"})},
            {"additionalProperties", false}};
    }
    return {
        {"type", "object"},
        {"properties", {
            {"tracks", {
                {"type", "array"},
                {"description", reasons ? "The chosen tracks, in play order"
                                        : "Library indices of the chosen tracks, in play order"},
                {"items", track}}}}},
        {"required", json::array({"tracks"})},
        {"additionalProperties", false}};
}

std::vector<std::string> AIPromptBuilder::parsePlaylistIndices(const std::string &response_text, size_t library_size,
                                                                std::unordered_map<size_t, std::string> *reasons)
{
    json indices;

    // Preferred form: the whole reply is {"tracks": [...]} (structured output)
    try
    {
        json parsed = json::parse(response_text);
        if (parsed.is_object() && parsed.contains("tracks"))
            indices = parsed["tracks"];
        else if (parsed.is_array())
            indices = parsed;
    }
    catch (const std::exception &e)
    {
        spdlog::debug("The reply is not plain JSON: {}", e.what());
    }

    // Fallback: the first [ ... last ] span, for replies with text around the JSON
    if (!indices.is_array())
    {
        size_t start = response_text.find('[');
        size_t end = response_text.rfind(']');
        if (start == std::string::npos || end == std::string::npos || start >= end)
            return {};
        try
        {
            indices = json::parse(response_text.substr(start, end - start + 1));
        }
        catch (const std::exception &)
        {
            return {};
        }
        if (!indices.is_array())
            return {};
    }

    std::vector<std::string> playlist;
    std::unordered_set<long long> seen;
    for (const auto &item : indices)
    {
        const json idx = item.is_object() ? item.value("index", json()) : item;
        if (!idx.is_number_integer())
            continue;
        long long i = idx.get<long long>();
        if (i < 0 || static_cast<size_t>(i) >= library_size || !seen.insert(i).second)
            continue;
        playlist.push_back(std::to_string(i));
        if (reasons && item.is_object() && item.contains("reason") && item["reason"].is_string())
            (*reasons)[static_cast<size_t>(i)] = item["reason"].get<std::string>();
    }
    return playlist;
}

namespace
{
    // Lowercase words from the request worth matching against tags: three or more
    // characters, not a number, not a common filler word
    std::vector<std::string> requestKeywords(const std::string &request)
    {
        static const std::unordered_set<std::string> stopwords = {
            "the", "and", "for", "with", "from", "that", "this", "some", "songs", "song",
            "music", "tracks", "track", "playlist", "play", "like", "by", "of", "me", "my",
            "make", "give", "want", "good", "best", "great", "really", "very", "more", "less",
            "about", "into", "while", "when", "lots", "any", "all", "just", "only", "please"};

        std::vector<std::string> words;
        std::string word;
        auto flush = [&]()
        {
            bool numeric = !word.empty() &&
                           std::all_of(word.begin(), word.end(), [](unsigned char c)
                                       { return std::isdigit(c); });
            if (word.size() >= 3 && !numeric && !stopwords.contains(word) &&
                std::find(words.begin(), words.end(), word) == words.end())
            {
                words.push_back(word);
            }
            word.clear();
        };
        for (unsigned char c : request)
        {
            if (std::isalnum(c) || c >= 0x80) // keep non-ASCII (UTF-8) letters
                word += static_cast<char>(std::tolower(c));
            else
                flush();
        }
        flush();
        return words;
    }

    std::string lower(const std::string &s)
    {
        std::string out = s;
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c)
                       { return std::tolower(c); });
        return out;
    }

    // Number of keywords found (as substrings) in the track's artist, album, title or genre
    size_t keywordScore(const TrackMetadata &track, const std::vector<std::string> &keywords)
    {
        if (keywords.empty())
            return 0;
        std::string tags = lower((track.artist ? *track.artist : "") + "\n" +
                                 (track.album ? *track.album : "") + "\n" +
                                 (track.title ? *track.title : track.filename) + "\n" +
                                 (track.genre ? *track.genre : ""));
        size_t score = 0;
        for (const auto &k : keywords)
        {
            if (tags.find(k) != std::string::npos)
                score++;
        }
        return score;
    }

    // Tracks like those of a playlist, going by some that are spread over all of it
    std::unordered_set<size_t> similarToPlaylist(const std::vector<size_t> &playlist,
                                                 const std::vector<TrackMetadata> &library, size_t count)
    {
        constexpr size_t kMostExamples = 10;
        constexpr size_t kMaxPerArtist = 3;
        const size_t examples = std::min(kMostExamples, playlist.size());
        std::unordered_set<size_t> similar;
        for (size_t i = 0; i < examples; i++)
        {
            const TrackMetadata &example = library[playlist[i * playlist.size() / examples]];
            const std::vector<size_t> found = SimilarTracks(example, library, count / examples + 1, kMaxPerArtist);
            similar.insert(found.begin(), found.end());
        }
        return similar;
    }
}

std::string AIPromptBuilder::buildPrompt(
    const std::string &user_request,
    const std::vector<TrackMetadata> &library_metadata,
    std::vector<size_t> &sampled_indices_out,
    const PromptConfig &config,
    const TrackMetadata *like)
{

    std::ostringstream prompt;
    const bool refining = !config.current.empty();
    const size_t most_shown = std::min(config.max_tracks_in_prompt + config.current.size(), library_metadata.size());

    prompt << "You are an expert music playlist curator. Your goal is to create a cohesive, "
           << "well-curated playlist based on the user's request.\n\n"
           << "User's request: ";
    if (refining)
    {
        prompt << "change the current playlist, given below the list of songs, like this: \"" << user_request << "\"\n"
               << kRefineAdvice << "\n\n";
    }
    else if (like)
    {
        prompt << "more songs like this one\n" << describeTrack(*like) << kLikeAdvice << "\n";
        if (!user_request.empty())
            prompt << "The user also asks: \"" << user_request << "\"\n";
        prompt << "\n";
    }
    else
    {
        prompt << "\"" << user_request << "\"\n\n";
    }
    const std::string variety = askForVariety(config.variety, "song");
    prompt << "CURATION PRINCIPLES:\n"
           << "- Create a cohesive listening experience, not just a list of matches\n"
           << "- Balance literal matches with thematic/vibe matches (e.g., 'upbeat' means energy, not just genre)\n"
           << "- "
           << (variety.empty() ? "Ensure diversity: avoid more than 3-4 consecutive tracks from the same artist or album" : variety)
           << "\n"
           << "- Consider flow and pacing: vary energy levels, mix eras and styles thoughtfully\n"
           << "- For broad requests (e.g., 'rock'), sample across subgenres and decades\n"
           << "- For specific requests (e.g., 'Beatles'), include variety from their catalog\n"
           << "- ";
    if (config.track_count > 0)
        prompt << askForTracks(std::min(config.track_count, most_shown), "songs");
    else if (refining)
        prompt << kKeepLength;
    else
        prompt << "If the user asks for a specific number of tracks, follow it; otherwise aim for 15-30 "
               << "(fewer for narrow requests, more for broad ones)";
    prompt << "\n\n";

    // Choose which tracks to show. Small libraries are shown whole. For large ones,
    // tracks whose tags match words in the request, or that are like the given
    // track, come first, then a random sample fills the remaining slots.
    sampled_indices_out.clear();

    if (library_metadata.size() <= most_shown)
    {
        for (size_t i = 0; i < library_metadata.size(); i++)
        {
            sampled_indices_out.push_back(i);
        }
    }
    else
    {
        std::vector<size_t> all_indices(library_metadata.size());
        std::iota(all_indices.begin(), all_indices.end(), 0);
        std::random_device rd;
        std::mt19937 g(rd());
        std::shuffle(all_indices.begin(), all_indices.end(), g);

        // Score by how many request keywords appear in the track's tags; the
        // shuffle above breaks ties randomly
        const auto keywords = requestKeywords(user_request);
        std::vector<std::pair<size_t, size_t>> scored; // (score, index)
        scored.reserve(all_indices.size());
        if (refining)
        {
            // The playlist itself always comes along, so that the model can keep any of it
            const std::unordered_set<size_t> current(config.current.begin(), config.current.end());
            const std::unordered_set<size_t> similar =
                similarToPlaylist(config.current, library_metadata, config.max_tracks_in_prompt / 2);
            for (size_t idx : all_indices)
            {
                scored.emplace_back(current.contains(idx) ? std::numeric_limits<size_t>::max()
                                                          : 2 * keywordScore(library_metadata[idx], keywords) +
                                                                (similar.contains(idx) ? 1 : 0),
                                    idx);
            }
        }
        else if (like)
        {
            constexpr size_t kMaxPerArtist = 5;
            const std::vector<size_t> similar =
                SimilarTracks(*like, library_metadata, config.max_tracks_in_prompt, kMaxPerArtist,
                              [&](const TrackMetadata &track)
                              { return static_cast<double>(keywordScore(track, keywords)); });
            const std::unordered_set<size_t> chosen(similar.begin(), similar.end());
            for (size_t idx : all_indices)
            {
                scored.emplace_back(chosen.contains(idx) ? 1 : 0, idx);
            }
        }
        else
        {
            for (size_t idx : all_indices)
            {
                scored.emplace_back(keywordScore(library_metadata[idx], keywords), idx);
            }
        }
        std::stable_sort(scored.begin(), scored.end(),
                         [](const auto &a, const auto &b)
                         { return a.first > b.first; });

        size_t matched = 0;
        for (size_t i = 0; i < most_shown; i++)
        {
            if (scored[i].first > 0)
                matched++;
            sampled_indices_out.push_back(scored[i].second);
        }
        // Library order keeps albums together in the list
        std::sort(sampled_indices_out.begin(), sampled_indices_out.end());

        prompt << "Note: the library has " << library_metadata.size() << " tracks. The list below shows "
               << most_shown << " of them";
        if (refining)
        {
            prompt << ": the current playlist, and others to choose from";
        }
        else if (matched > 0)
        {
            prompt << ": " << matched
                   << (like ? " with tags like the song's" : " whose tags match words in the request")
                   << ", plus a random sample";
        }
        else
        {
            prompt << ", chosen at random";
        }
        prompt << ".\n\n";
    }

    prompt << "Available songs in library:\n";

    for (size_t i = 0; i < sampled_indices_out.size(); i++)
    {
        const auto &track = library_metadata[sampled_indices_out[i]];

        // A line break in a tag would break up the numbered list
        prompt << (i + 1) << ". ";

        if (track.title)
        {
            prompt << SafeText(*track.title);
        }
        else
        {
            prompt << SafeText(track.filename);
        }

        if (config.include_artist && track.artist)
        {
            prompt << " - " << SafeText(*track.artist);
        }

        if (config.include_album && track.album)
        {
            prompt << " (" << SafeText(*track.album) << ")";
        }

        if (config.include_genre && track.genre)
        {
            prompt << " [" << SafeText(*track.genre) << "]";
        }

        if (config.include_year && track.year)
        {
            prompt << " {" << *track.year << "}";
        }

        prompt << "\n";
    }

    if (refining)
    {
        // Without brackets, so that a reply that repeats it isn't taken for the answer
        std::vector<size_t> numbers(library_metadata.size());
        for (size_t i = 0; i < sampled_indices_out.size(); i++)
            numbers[sampled_indices_out[i]] = i + 1;
        prompt << "\nThe current playlist has these songs, in this order: ";
        for (size_t i = 0; i < config.current.size(); i++)
            prompt << (i == 0 ? "" : ", ") << numbers[config.current[i]];
        for (size_t i = 0; i < config.pinned.size(); i++)
            prompt << (i == 0 ? "\nKeep these of them in any case: " : ", ") << numbers[config.pinned[i]];
        prompt << "\nGive the whole new playlist, including the songs you keep.\n";
    }

    prompt << "\nReply with just a JSON array of song numbers from the list above, "
           << "in the order they should play, and no other text.\n"
           << "Example response: [1, 5, 12, 23, 45]\n";

    return prompt.str();
}

namespace
{
// Returns the index of the ']' that closes the '[' at `open`, or npos.
// Brackets inside JSON strings are ignored.
size_t FindMatchingBracket(const std::string &text, size_t open)
{
    int depth = 0;
    bool in_string = false;
    for (size_t i = open; i < text.size(); ++i)
    {
        const char c = text[i];
        if (in_string)
        {
            if (c == '\\')
                ++i; // skip the escaped character
            else if (c == '"')
                in_string = false;
            continue;
        }
        if (c == '"')
            in_string = true;
        else if (c == '[')
            ++depth;
        else if (c == ']' && --depth == 0)
            return i;
    }
    return std::string::npos;
}

bool IsIntegerArray(const json &value)
{
    return value.is_array() && !value.empty() &&
           std::all_of(value.begin(), value.end(),
                       [](const json &v) { return v.is_number_integer(); });
}

// Finds the first bracketed span in the text that parses as a non-empty JSON
// array of integers. Models often wrap the answer in prose, code fences or
// notes that contain brackets of their own, so the span from the first '['
// to the last ']' is not reliable.
bool ExtractIndexArray(const std::string &text, json &out)
{
    for (size_t open = text.find('['); open != std::string::npos; open = text.find('[', open + 1))
    {
        const size_t close = FindMatchingBracket(text, open);
        if (close == std::string::npos)
            continue;
        json candidate = json::parse(text.begin() + open, text.begin() + close + 1,
                                     nullptr, /*allow_exceptions=*/false);
        if (IsIntegerArray(candidate))
        {
            out = std::move(candidate);
            return true;
        }
    }
    return false;
}
} // namespace

std::string AIPromptBuilder::describeApiError(const std::string &response_body)
{
    constexpr size_t kMaxLength = 300;
    json body = json::parse(response_body, nullptr, /*allow_exceptions=*/false);
    if (!body.is_object() || !body.contains("error") || !body["error"].is_object() ||
        !body["error"].contains("message") || !body["error"]["message"].is_string())
    {
        return "";
    }
    std::string message = SafeText(body["error"]["message"].get<std::string>());
    if (message.size() > kMaxLength)
    {
        size_t cut = kMaxLength;
        while (cut > 0 && (static_cast<unsigned char>(message[cut]) & 0xC0) == 0x80)
        {
            --cut; // don't split a UTF-8 character
        }
        message = message.substr(0, cut) + "...";
    }
    return message;
}

std::vector<std::string> AIPromptBuilder::parseJsonResponse(
    const std::string &response_text,
    const std::vector<size_t> &sampled_indices,
    const Reporter &reporter)
{

    try
    {
        json song_indices;
        if (!ExtractIndexArray(response_text, song_indices))
        {
            // The reply can be long (up to the token limit): keep it in the
            // log, not on the terminal
            spdlog::error("No JSON array of song numbers in the model's reply:\n{}", response_text);
            reporter.error("The model's reply has no list of song numbers (full reply in ~/.cache/vibe-playlist/vibe-playlist.log)");
            return {};
        }

        std::vector<std::string> playlist;
        std::unordered_set<size_t> seen;
        for (const auto &idx : song_indices)
        {
            // Song numbers are 1-based; anything outside 1..size is dropped.
            // Compare before subtracting, so the smallest int64 can't overflow.
            const int64_t number = idx.get<int64_t>();
            if (number < 1 || number > static_cast<int64_t>(sampled_indices.size()))
            {
                continue;
            }
            // Map back to the original library index; models often repeat a
            // song, so keep only its first appearance
            const size_t original_idx = sampled_indices[static_cast<size_t>(number - 1)];
            if (seen.insert(original_idx).second)
            {
                playlist.push_back(std::to_string(original_idx));
            }
        }

        return playlist;
    }
    catch (const std::exception &e)
    {
        reporter.error(std::string("Failed to parse AI response: ") + e.what());
        return {};
    }
}
