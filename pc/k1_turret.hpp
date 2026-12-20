// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <string_view>

namespace k1pad {
// The game opens its active area in currentgame. Reading source archives in
// modules, browsing save slots and copying unrelated files do not select it.
inline std::atomic<bool> inTurret{false};
inline void areaOpened(std::string_view path) noexcept {
    constexpr std::string_view root="/mnt/drive_k/currentgame/";
    if (path.size()<=root.size()+4) return;
    auto equal=[](std::string_view a,std::string_view lower) {
        if (a.size()!=lower.size()) return false;
        for (std::size_t i=0;i<a.size();++i) {
            const char c=a[i];
            if ((c>='A' && c<='Z' ? char(c-'A'+'a') : c)!=lower[i]) return false;
        }
        return true;
    };
    if (!equal(path.substr(0,root.size()),root)) return;
    const auto file=path.substr(root.size());
    if (file.find_first_of("/\\")!=std::string_view::npos) return;
    const auto ext=file.substr(file.size()-4);
    if (!(equal(ext,".rim") || equal(ext,".sav") || equal(ext,".mod"))) return;
    inTurret.store(equal(file.substr(0,file.size()-4),"m12ab"),std::memory_order_relaxed);
}
}
