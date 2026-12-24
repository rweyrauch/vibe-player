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
#include <csignal>
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

#include <pthread.h>

// Writing to a connection that is closed sends this thread SIGPIPE, which would end the
// program. While one of these exists, the write just fails instead. Make it before the
// client, as closing an encrypted connection writes too. Threads started meanwhile are
// covered as well.
class NoBrokenPipeSignal
{
public:
    NoBrokenPipeSignal()
    {
        sigemptyset(&pipe_);
        sigaddset(&pipe_, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &pipe_, &before_);
    }
    ~NoBrokenPipeSignal()
    {
        if (sigismember(&before_, SIGPIPE) == 1)
        {
            return;
        }
        // One that is waiting would arrive as soon as it is allowed again
        const struct timespec no_wait = {0, 0};
        while (sigtimedwait(&pipe_, nullptr, &no_wait) == SIGPIPE)
        {
        }
        pthread_sigmask(SIG_SETMASK, &before_, nullptr);
    }
    NoBrokenPipeSignal(const NoBrokenPipeSignal &) = delete;
    NoBrokenPipeSignal &operator=(const NoBrokenPipeSignal &) = delete;

private:
    sigset_t pipe_ = {};
    sigset_t before_ = {};
};

// Sends a JSON request and waits for the answer. When a stop is requested, it ends
// soon after, without a response. Client is httplib::Client or httplib::SSLClient, and
// needs a NoBrokenPipeSignal.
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
