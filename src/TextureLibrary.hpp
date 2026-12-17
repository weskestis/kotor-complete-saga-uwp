// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "GameFiles.hpp"
#include "TextureDecoder.hpp"
#include "TexturePack.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace saga {
struct Preview {
    TextureImage image;
    std::string source, name, warning;
    std::size_t index{}, count{};
    unsigned game{1};
    bool calibration{false};
};

// Accessed by one worker at a time. Keeps file offsets only, never entire packs.
class TextureLibrary {
public:
    // Creates both import folders. A rescan also picks up uploads after launch.
    Preview scan(const std::filesystem::path& localState, unsigned game);
    // Read-only input. The caller may discard its file list after this call.
    Preview scan(const GameFiles& files, unsigned game);
    Preview move(int step);
private:
    struct Source {
        GameFile file;
        std::vector<TextureEntry> entries;
    };
    std::vector<Source> sources_;
    std::size_t count_{}, index_{};
    unsigned game_{1};
    std::string warning_;
    void beginScan(unsigned game);
    Preview indexFiles(const GameFiles& files);
    Preview load() const;
};
}
