// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
namespace k1 {
// The native save format stores world state and scheduled script continuations.
// Installations must supply the original area data when restoring a slot.
constexpr std::uint32_t native_save_version = 3;
std::filesystem::path save_backup(const std::filesystem::path& slot);
} // namespace k1
