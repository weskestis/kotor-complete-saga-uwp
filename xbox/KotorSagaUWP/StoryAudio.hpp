// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../src/GameFiles.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kotor::xbox {
// Only load() reads storage, so a room worker can prepare the optional
// bank on either a WinRT USB apartment or the internal ZIP reader.
class StoryAudio final {
public:
    using Bank = std::shared_ptr<const std::vector<std::uint8_t>>;
    static Bank load(const saga::GameFiles& files) noexcept;

    StoryAudio() noexcept;
    ~StoryAudio();
    StoryAudio(const StoryAudio&) = delete;
    StoryAudio& operator=(const StoryAudio&) = delete;
    bool start(Bank bank) noexcept;
    // Called each frame. An unchanged voice ref never restarts a finished line.
    void update(const std::string& voiceRef, bool combat=false, bool taris=false) noexcept;
    void effect(const std::string& cue) noexcept;
    void pause(bool paused) noexcept;
    void stop() noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
