// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <functional>
#include <string>

namespace k1 {
using Progress = std::function<void(int, const std::string&)>;
// Returns an empty path when no full installation or archive is present.
// The legacy desktop program, DLLs and codecs are never installed or executed.
std::filesystem::path install_game(const std::filesystem::path& state, Progress progress={});
}
