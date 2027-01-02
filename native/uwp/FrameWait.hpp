// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Windows.h>
#include <chrono>
#include <cstdint>
#include <thread>

namespace k1 {
// One timer per render thread. Never change the system timer period.
// Spend the bulk of the interval asleep, then yield to the exact deadline.
class FrameWait {
    HANDLE timer=nullptr;
    void release() noexcept {
        if(timer)CloseHandle(timer);
        timer=nullptr;
    }
public:
    explicit FrameWait(bool request=true) noexcept {
        if(request)timer=CreateWaitableTimerExW(nullptr,nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE);
    }
    ~FrameWait(){release();}
    FrameWait(const FrameWait&)=delete;
    FrameWait& operator=(const FrameWait&)=delete;
    bool precise() const noexcept {return timer!=nullptr;}
    static std::int64_t now() noexcept {
        using namespace std::chrono;
        return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    }
    void until(std::int64_t deadline) noexcept {
        auto left=deadline-now();
        if(left<=0)return;
        if(timer&&left>600000){
            // Negative due times are relative, in units of 100 ns. Keep
            // a short tail for wakeup latency. Bound the wait on CoreWindow.
            LARGE_INTEGER due{};
            due.QuadPart=-((left-350000)/100);
            if(!SetWaitableTimerEx(timer,&due,0,nullptr,nullptr,nullptr,0)||
               WaitForSingleObjectEx(timer,25,FALSE)!=WAIT_OBJECT_0){
                release();
                left=deadline-now();
            }
        }
        if(!timer&&left>1200000)
            std::this_thread::sleep_for(std::chrono::nanoseconds(left-800000));
        while(now()<deadline)std::this_thread::yield();
    }
};
}
