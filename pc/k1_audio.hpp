// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <SDL.h>
#include <algorithm>
#include <cstdint>
#include <mutex>

namespace k1audio {
// Wine's OSS playback uses one SDL output. Device changes, writes and close
// may arrive on different guest threads. SDL owns the queue, format conversion
// and resampling, so no callback ever touches a closing guest object.
class Output {
    inline static std::mutex host;
    inline static SDL_AudioDeviceID device = 0;
    inline static Output* owner = nullptr;
    inline static std::uint64_t session = 1;
    std::uint64_t openedSession = 0;
    SDL_AudioSpec spec{};
    bool enabled = false;
    Uint32 lastAttempt = 0;
    Uint32 lastTick = 0;
    Uint32 silentBytes = 0;
    Uint32 remainder = 0;

    static void disconnect() {
        if (device) SDL_CloseAudioDevice(device);
        device = 0;
        owner = nullptr;
    }

    void connect(Uint32 now) {
        disconnect();
        lastAttempt = now;
        owner = this;
        device = SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
        if (device) SDL_PauseAudioDevice(device, 0);
        else SDL_Log("PC sound temporarily unavailable: %s", SDL_GetError());
    }

public:
    Output() = default;
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;
    ~Output() { close(); }

    void open(SDL_AudioFormat format, Uint32 rate, Uint32 channels, bool sound, Uint32 now) {
        std::lock_guard<std::mutex> guard(host);
        spec = {};
        spec.format = format;
        spec.channels = channels == 1 ? 1 : 2;
        spec.freq = rate > 0 && rate <= 384000 ? static_cast<int>(rate) : 44100;
        spec.samples = 1024;
        openedSession = session;
        enabled = sound;
        lastTick = now;
        silentBytes = remainder = 0;
        if (enabled) connect(now);
        else if (owner == this) disconnect();
    }

    bool isOpen() const {
        std::lock_guard<std::mutex> guard(host);
        return openedSession == session;
    }

    void close() {
        std::lock_guard<std::mutex> guard(host);
        // Let the last queued samples drain. A stale handle must never shut
        // down the current device. A new stream starts with a fresh queue.
        if (owner == this) owner = nullptr;
        openedSession = 0;
    }

    static void shutdown() {
        std::lock_guard<std::mutex> guard(host);
        // Invalidate every stream, including displaced handles that would
        // otherwise reopen the device after the last owner's shutdown.
        ++session;
        disconnect();
    }

    Uint32 write(const Uint8* data, Uint32 size, Uint32 now) {
        std::lock_guard<std::mutex> guard(host);
        if (openedSession != session || !size || !data) return 0;
        const Uint32 frame = spec.channels * (SDL_AUDIO_BITSIZE(spec.format) / 8);
        if (!frame) return 0;
        const Uint32 bytesPerSecond = static_cast<Uint32>(spec.freq) * frame;
        const Uint32 limit = ((static_cast<Uint32>(spec.freq) + 7) / 8) * frame;
        if (owner == this && device && SDL_GetAudioDeviceStatus(device) == SDL_AUDIO_STOPPED) {
            disconnect();
            owner = this;
            lastAttempt = now;
        }
        if (enabled && (!owner || (owner == this && !device && now - lastAttempt >= 1000)))
            connect(now);
        if (owner == this && device) {
            const Uint32 queued = SDL_GetQueuedAudioSize(device);
            if (queued >= limit) return 0;
            const Uint32 accepted = (std::min)(size, limit - queued);
            if (SDL_QueueAudio(device, data, accepted) == 0) return accepted;
            SDL_Log("PC sound queue failed: %s", SDL_GetError());
            disconnect();
            owner = this;
            lastAttempt = now;
        }
        // Keep Wine's clock advancing during device loss or muted playback.
        // Retain fractional bytes between rapid writes and handle tick wrap.
        const std::uint64_t scaled = std::uint64_t(now - lastTick) * bytesPerSecond + remainder;
        lastTick = now;
        const auto played = scaled / 1000;
        silentBytes = played >= silentBytes ? 0 : silentBytes - static_cast<Uint32>(played);
        remainder = silentBytes ? static_cast<Uint32>(scaled % 1000) : 0;
        size = (std::min)(size, limit - silentBytes);
        silentBytes += size;
        return size;
    }
};
}
