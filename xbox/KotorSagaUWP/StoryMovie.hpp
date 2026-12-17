// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include <string>

struct ID2D1DeviceContext;
namespace saga { struct GameFiles; }

namespace kotor::xbox {
// Load from the player's game catalog on the room worker, then transfer
// ownership to the app thread before calling any playback methods.
class StoryMovie final {
public:
    StoryMovie();
    ~StoryMovie();
    StoryMovie(const StoryMovie&)=delete;
    StoryMovie& operator=(const StoryMovie&)=delete;
    bool load(const saga::GameFiles& files) noexcept;
    bool start(const std::string& name) noexcept;
    bool playing() const noexcept;
    void pause(bool paused) noexcept;
    void stop() noexcept;
    // Enter with a D2D draw in progress and an identity transform.
    // The clock advances here. Invalid or missing frames end the movie.
    void draw(ID2D1DeviceContext* context) noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
