// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <functional>
#include <istream>
#include <memory>
#include <string>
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
    // Only shown when a scan produced no complete room.
    std::string roomHint{};
};
GameFiles localGameFiles(const std::filesystem::path& gameRoot);
// Device Portal uploads are scoped to this game's sandbox and named
// KOTOR1/KOTOR2 packs placed directly in the app's LocalState folder.
GameFiles portalGameFiles(const std::filesystem::path& state,unsigned game,std::string* log=nullptr);
bool gameSubfolder(const std::filesystem::path& name);
bool supportedFile(const std::filesystem::path& name);
}
