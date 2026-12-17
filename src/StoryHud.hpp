// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>
namespace saga {
struct StoryHud {
    // Permanent overlays, suppressed when a modal is showing.
    std::string area,objective,player,companion;
    std::string prompt,feedback,controls;
    int health{},maxHealth{},level{},medpacks{},grenades{};
    // Next navigation step. Bearing is in radians relative to the camera,
    // positive clockwise, zero straight ahead. Distance follows the path.
    bool waypoint{};
    float bearing{},distance{};
    // Combat overlays.
    std::string enemy;
    int enemyHp{},enemyMax{};
    float recovery{}; // 0..1 where 1 is ready
    // A nonempty title opens a modal. Text is UTF-8. Show choice cursor.
    std::string title,body;
    std::vector<std::string> choices;
    int selected{};
    bool dialogue{}; // bottom panel so speaker stays visible
};
}
