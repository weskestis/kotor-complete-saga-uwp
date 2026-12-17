// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <functional>
#include <istream>
#include <memory>
#include <vector>

namespace saga {
// A game-relative display path and an opener for this exact file. Pack
// offsets can be read directly even when WinRT grants no native file path.
struct GameFile {
    std::filesystem::path path;
    std::function<std::unique_ptr<std::istream>()> open;
};
struct GameFiles {
    std::vector<GameFile> files;
};
GameFiles localGameFiles(const std::filesystem::path& gameRoot);
bool gameSubfolder(const std::filesystem::path& name);
bool supportedFile(const std::filesystem::path& name);
}
