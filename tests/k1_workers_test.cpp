// SPDX-License-Identifier: GPL-2.0-or-later
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using U64 = std::uint64_t;
using DWORD = unsigned;
using HANDLE = void*;
using PVOID = void*;
using LPVOID = void*;
#define WINAPI
#define BOXEDWINE_BINARY_TRANSLATOR
#define BOXEDWINE_MULTI_THREADED
#define BOXEDWINE_CRITICAL_SECTION_WITH_CONDITION(condition)
struct KThread;
struct KProcess;
using KProcessPtr = std::shared_ptr<KProcess>;
static bool failCreate;
static int nativeHandle, seh_filter;
static std::thread worker;
static std::atomic<int> closes{0};
static bool affine;
static std::atomic<bool> cancelled{false};
static std::promise<void> releasing, resume;
struct BtCPU {
    U64 nativeHandle = 0;
    KThread* thread;
    void startThread();
    void run() {
        assert(nativeHandle && affine);
        while (!cancelled.load()) std::this_thread::yield();
    }
};
struct KThread {
    BtCPU* cpu;
    KProcessPtr process;
    static void setCurrentThread(KThread*) {}
};
struct KProcess {
    bool registered = true;
    bool isSystemProcess() { return false; }
    unsigned getThreadCount() { return registered; }
    void killAllThreads() {
        registered = false;
        cancelled = true;
    }
    void deleteThread(KThread* thread) {
        // The guest list is empty. Native code pages still need our caches.
        releasing.set_value();
        resume.get_future().wait();
        delete thread->cpu;
        delete thread;
    }
};
struct KSystem {
    static constexpr unsigned cpuAffinityCountForApp = 1;
    inline static bool shutingDown = false;
    struct Process { KProcessPtr value; };
    inline static std::vector<Process> processes;
    static void destroy();
};
struct Platform {
    static void setCpuAffinityForThread(KThread* thread, unsigned) {
        assert(thread->cpu->nativeHandle == reinterpret_cast<U64>(&nativeHandle));
        affine = true;
    }
};
static HANDLE CreateThread(void*, unsigned, DWORD(*run)(LPVOID), LPVOID arg, unsigned flags, void*) {
    assert(flags == 0);
    if (failCreate) return nullptr;
    worker = std::thread(run, arg);
    std::this_thread::sleep_for(5ms); // let the new thread try to start immediately
    return &nativeHandle;
}
static void CloseHandle(HANDLE handle) { assert(handle == &nativeHandle); ++closes; }
static PVOID AddVectoredExceptionHandler(unsigned, int) { return &seh_filter; }
[[noreturn]] static void kpanic(const char* why) { throw std::runtime_error(why); }

#include "workers.inc"

int main() {
    auto* thread = new KThread{new BtCPU, std::make_shared<KProcess>()};
    thread->cpu->thread = thread;
    KSystem::processes.push_back({thread->process});
    failCreate = true;
    try { scheduleThread(thread); assert(false); } catch (const std::runtime_error&) {}
    assert(platformThreadCount == 0 && closes == 0 && !worker.joinable());
    failCreate = false;
    scheduleThread(thread);
    assert(platformThreadCount == 1);
    auto exit = std::async(std::launch::async, KSystem::destroy);
    releasing.get_future().wait();
    assert(exit.wait_for(20ms) == std::future_status::timeout);
    resume.set_value();
    exit.get();
    assert(platformThreadCount == 0 && KSystem::processes.front().value.use_count() == 1);
    worker.join();
    assert(closes == 1);
    std::cout << "Worker creation failure, immediate start, handle lifetime and cache teardown passed\n";
}
