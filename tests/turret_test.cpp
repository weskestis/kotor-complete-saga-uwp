// SPDX-License-Identifier: GPL-2.0-or-later
#include "../pc/k1_turret.hpp"
#include <cassert>
#include <cstdio>
int main() {
    using k1pad::areaOpened;
    using k1pad::inTurret;
    assert(!inTurret);
    for (auto name:{"", "M12ab.rim", "/mnt/drive_k/modules/M12ab.rim",
                   "/mnt/drive_k/currentgame/m12ab_s.rim", "/mnt/drive_k/currentgame/M12ab.rim.tmp",
                   "/mnt/drive_k/currentgame/save/m12ab.rim", "/mnt/drive_k/currentgame/aM12ab.rim",
                   "/mnt/drive_k/currentgames/m12ab.rim", "/mnt/drive_c/currentgame/m12ab.rim"}) {
        areaOpened(name);
        assert(!inTurret);
    }
    for(auto file:{"/mnt/drive_k/currentgame/M12ab.rim","/mnt/drive_k/CURRENTGAME/m12ab.SAV",
                   "/mnt/drive_k/currentgame/M12AB.mod"}) {
        areaOpened(file);
        assert(inTurret);
        for(auto item:{"/mnt/drive_k/currentgame/notes.txt", "/mnt/drive_k/modules/tar_m03mg.rim",
                       "/mnt/drive_k/gameinprogress/ebo_m12aa.sav", "/mnt/drive_k/currentgame/test/a.rim",
                       "/mnt/drive_k/currentgame/a.sav.bak"}) {
            areaOpened(item);
            assert(inTurret);
        }
        areaOpened("/mnt/drive_k/currentgame/ebo_m12aa.sav");
        assert(!inTurret);
    }
    areaOpened("/mnt/drive_k/currentgame/m12ab.rim");
    areaOpened("/mnt/drive_k/currentgame/tar_m03mg.rim");
    assert(!inTurret);
    std::puts("Turret detection, case, transition and unrelated files passed");
}
