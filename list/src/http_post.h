/*
 * vibe-player
 * list/src/http_post.h
 *
 * An HTTP request that another thread can cancel.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef HTTP_POST_H
#define HTTP_POST_H

#include <httplib.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

// Sends a JSON request and waits for the answer. When a stop is requested, it ends
// soon after, without a response. Client is httplib::Client or httplib::SSLClient.
template <typename Client>
httplib::Result PostJson(Client &client, const std::string &path, const httplib::Headers &headers,
                         const std::string &body, const std::stop_token &stop)
{
    if (stop.stop_requested())
    {
        return {nullptr, httplib::Error::Canceled};
    }
    if (!stop.stop_possible())
    {
        return client.Post(path, headers, body, "application/json");
    }

    std::mutex mutex;
    std::condition_variable_any changed;
    bool done = false;
    std::jthread watcher([&]()
                         {
        std::unique_lock lock(mutex);
        changed.wait(lock, stop, [&]() { return done; });
        // A request that is just starting forgets an earlier stop(), so repeat it
        while (!done)
        {
            client.stop();
            changed.wait_for(lock, std::chrono::milliseconds(20), [&]() { return done; });
        } });
    httplib::Result result = client.Post(path, headers, body, "application/json");
    {
        const std::lock_guard lock(mutex);
        done = true;
    }
    changed.notify_all();
    return result;
}

#endif // HTTP_POST_H
