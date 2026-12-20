// SPDX-License-Identifier: GPL-2.0-or-later
#include "../pc/k1_dispatch.hpp"
#include <atomic>
#include <cassert>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

int main() {
    k1ui::Dispatch queue;
    using Id = std::int32_t;
    int calls = 0;
    Id failed = 0;
    assert(queue.send([&]{ ++calls; return 1u; }, [&](Id id){failed = id; return false;}) == 0);
    queue.run(failed);
    assert(calls == 0);

    // Deliveries may be delayed or duplicated. A cancelled event or an old
    // event arriving during a new request must not run a reused callback.
    for (int i = 0; i < 200; ++i) {
        std::promise<Id> posted;
        auto result = std::async(std::launch::async, [&] {
            int local = 17;
            return queue.send([&] { ++calls; return local; },
                              [&](Id id) { posted.set_value(id); return true; });
        });
        auto id = posted.get_future().get();
        queue.run(failed);
        queue.run(id);
        queue.run(id);
        assert(result.get() == 17 && calls == i + 1);
        failed = id;
    }
    std::promise<Id> bad;
    auto error = std::async(std::launch::async, [&] {
        return queue.send([]() -> unsigned { throw std::logic_error("test"); },
                          [&](Id id){ bad.set_value(id); return true; });
    });
    queue.run(bad.get_future().get());
    try { error.get(); assert(false); } catch (const std::logic_error&) {}

    // Explicit shutdown while one call is executing and others are queued.
    std::promise<Id> first;
    std::promise<void> entered, finish;
    auto beforeStop = std::async(std::launch::async, [&] {
        return queue.send([&] { entered.set_value(); finish.get_future().wait(); return 42; },
                          [&](Id id) { first.set_value(id); return true; });
    });
    std::thread consumer([&] { queue.run(first.get_future().get()); });
    entered.get_future().wait();
    std::atomic<unsigned> unexpected{0};
    std::vector<std::future<unsigned>> blocked;
    std::vector<Id> pending;
    for (int i=0; i<16; ++i) {
        auto posted = std::make_shared<std::promise<Id>>();
        blocked.emplace_back(std::async(std::launch::async, [&, posted] {
            return queue.send([&] { ++unexpected; return 1; },
                              [&](Id id) { posted->set_value(id); return true; });
        }));
        pending.push_back(posted->get_future().get());
    }
    queue.stop();
    assert(queue.closing());
    for (auto& worker : blocked) assert(worker.get() == 0);
    for (auto id : pending) queue.run(id);
    assert(beforeStop.wait_for(std::chrono::seconds(0)) != std::future_status::ready);
    finish.set_value();
    consumer.join();
    assert(beforeStop.get() == 42);
    queue.stop();
    assert(queue.send([] {return 1;}, [&](Id) {++unexpected; return true;}) == 0);
    assert(unexpected == 0);
    std::cout << "SDL dispatch: 200 deliveries, rejected and duplicate events, exceptions, "
                 "shutdown with 16 waiting and one in flight passed\n";
}
