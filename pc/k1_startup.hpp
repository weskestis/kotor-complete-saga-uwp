// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <initializer_list>
#include <cstdint>
#include <string_view>

namespace k1intro {
// Wine restores focus to the main window when a Bink window closes. On a
// rapid skip the next movie may already be in front. Activating the covered
// window then tells the game to minimize itself before the menu is created.
struct Startup {
    std::atomic<bool> movies{false}, presented{false};
    std::uint32_t primary=0; // only accessed under XServer's keyboardMutex
    void opened(std::string_view path) noexcept {
        if (movies.load(std::memory_order_relaxed) || presented.load()) return;
        for (auto name : {std::string_view("/mnt/drive_k/movies/leclogo.bik"),
                          std::string_view("/mnt/drive_k/movies/biologo.bik"),
                          std::string_view("/mnt/drive_k/movies/legal.bik")}) {
            if (path.size()!=name.size()) continue;
            std::size_t i=0;
            for (; i<path.size(); ++i) {
                const char c=path[i];
                if ((c>='A' && c<='Z' ? char(c-'A'+'a') : c)!=name[i]) break;
            }
            if (i==name.size()) { movies=true; return; }
        }
    }
    bool covered(std::uint32_t requested, std::uint32_t current, bool visibleMovie) noexcept {
        if (presented.load() || !requested) return false;
        if (!primary) primary=requested;
        return movies.load() && requested==primary && current && current!=primary && visibleMovie;
    }
    void swap() noexcept { if (movies.load(std::memory_order_relaxed)) presented=true; }
};
inline Startup startup;
}
