// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace k1ui {
// SDL carries only a request number. No guest pointer or stack reference
// remains in the SDL event queue when an interrupted request is cancelled.
class Dispatch {
    struct Request {
        std::function<std::uint32_t()> work;
        std::condition_variable ready;
        std::exception_ptr error;
        std::uint32_t result = 0;
        bool finished = false;
    };
    std::mutex lock;
    std::unordered_map<std::int32_t, Request*> waiting;
    std::int32_t serial = 0;
    bool stopped = false;
public:
    template<class Post>
    std::uint32_t send(std::function<std::uint32_t()> work, Post post) {
        Request request;
        request.work = std::move(work);
        std::unique_lock<std::mutex> guard(lock);
        if (stopped) return 0;
        do {
            serial = serial == 0x7fffffff ? 1 : serial + 1;
        } while (waiting.count(serial));
        const auto id = serial;
        waiting.emplace(id, &request);
        // Post must enqueue only. A filtered event or a full SDL queue cannot
        // be delivered. Neither case should leave the calling thread waiting.
        if (!post(id)) {
            waiting.erase(id);
            return 0;
        }
        // Guest signal/termination wakes Boxedwine conditions. The native
        // condition keeps captures alive until the UI finishes or cancels.
        request.ready.wait(guard, [&] { return request.finished; });
        if (request.error) std::rethrow_exception(request.error);
        return request.result;
    }

    void run(std::int32_t id) {
        Request* request;
        {
            std::lock_guard<std::mutex> guard(lock);
            auto item = waiting.find(id);
            if (item == waiting.end()) return;
            request = item->second;
            waiting.erase(item);
        }
        // No lock across guest code. stop() may cancel waiting requests, but
        // an in-flight request must complete before its caller can unwind.
        try {
            request->result = request->work();
        } catch (...) {
            request->error = std::current_exception();
        }
        std::lock_guard<std::mutex> guard(lock);
        request->finished = true;
        request->ready.notify_one();
    }

    void stop() {
        std::lock_guard<std::mutex> guard(lock);
        stopped = true;
        for (auto& entry : waiting) {
            entry.second->finished = true;
            entry.second->ready.notify_one();
        }
        waiting.clear();
    }

    bool closing() {
        std::lock_guard<std::mutex> guard(lock);
        return stopped;
    }
};
}
