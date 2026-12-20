// SPDX-License-Identifier: GPL-2.0-or-later
#define SDL_MAIN_HANDLED
#include "../pc/k1_audio.hpp"
#include <array>
#include <atomic>
#include <cassert>
#include <iostream>
#include <thread>

int main() {
    // With no device, Wine must still make progress. Simulate timer wrap.
    using k1audio::Output;
    constexpr Uint32 start = 0xfffffff0u;
    constexpr Uint32 budget = 44100 * 4 / 8 + 2;
    std::array<Uint8, 32768> block{};
    block.fill(58);
    Output voice, next;
    auto waitForPlayback = [&](Output& out, Uint32 tick) {
        // Keep the simulated guest clock fixed. Only an actual SDL dequeue
        // can free any room here, even on a busy shared build machine.
        auto began = SDL_GetTicks();
        while (out.write(block.data(), 4, tick) != 4) {
            assert(SDL_GetTicks() - began < 3000);
            SDL_Delay(5);
        }
    };
    voice.open(AUDIO_S16LSB, 44100, 2, true, start);
    assert(voice.isOpen());
    assert(voice.write(block.data(), block.size(), start) == budget);
    assert(voice.write(block.data(), 4, start) == 0);
    assert(voice.write(block.data(), block.size(), start + 32) == 5644);
    assert(voice.write(block.data(), block.size(), start + 33) == 177);

    SDL_SetMainReady();
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    assert(SDL_Init(SDL_INIT_AUDIO) == 0);
    // The same handle recovers automatically after a failed device open.
    assert(voice.write(block.data(), block.size(), start + 1001) == budget);
    waitForPlayback(voice, start + 1001);

    // A second stream can take over without depending on a stale first
    // stream to finish playback or pending-close state to clear.
    for (unsigned i = 0; i < 8; ++i) {
        next.open(AUDIO_S16LSB, 48000, 2, true, 0);
        voice.close();
        assert(!voice.isOpen());
        assert(voice.write(block.data(), 4, 0) == 0);
        assert(next.write(block.data(), block.size(), 0) == 24000);
        waitForPlayback(next, 0);
        next.close();
        next.open(AUDIO_U8, 22050, 1, true, 0);
        assert(next.write(block.data(), block.size(), 0) == 2757);
        next.close();
        voice.open(AUDIO_S16LSB, 44100, 2, true, 0);
        assert(voice.write(block.data(), block.size(), 0) == budget);
    }
    // Race a writer against close and final shutdown, including stale writes.
    std::atomic<bool> writing{true};
    std::thread producer([&] {
        while (writing.load()) voice.write(block.data(), 256, SDL_GetTicks());
    });
    SDL_Delay(20);
    Output::shutdown();
    writing.store(false);
    producer.join();
    assert(!voice.isOpen());
    assert(voice.write(block.data(), 4, SDL_GetTicks()) == 0);
    voice.open(AUDIO_U8, 22050, 1, true, 0);
    next.open(AUDIO_S16LSB, 44100, 2, true, 0);
    Output::shutdown();
    assert(!voice.isOpen() && !next.isOpen());
    assert(voice.write(block.data(), 4, 3000) == 0);
    SDL_Quit();
    std::cout << "SDL audio: absent device, retry, wrapped clock, 24 format changes, "
                 "overlapping handles and concurrent shutdown passed\n";
}
