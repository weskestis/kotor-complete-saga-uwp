// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <set>
#include <string>

namespace k1pc {
// end_room5 camera 31 waits for the scripted death of end_cut2_sith5.
// Queue the removal of his last-HP protection before the 0.1-second hit.
// Derive the override only from this installation's verified GOG 1.03 RIM.
template<class DigestMatches>
bool repairBoardingCutscene(const std::filesystem::path& game, std::ostream& log,
                            DigestMatches matches) noexcept {
    namespace fs=std::filesystem;
    auto report=[&](const char* message) noexcept {
        try { log<<"Endar Spire boarding: "<<message<<std::endl; } catch (...) {}
    };
    try {
        const auto modules=game/"modules", overrides=game/"Override";
        auto lower=[](const fs::path& path) {
            auto name=path.filename().string();
            for (char& c:name) if (c>='A' && c<='Z') c=char(c-'A'+'a');
            return name;
        };
        // The only allowed pre-existing Override is the verified Taris fix.
        // Refuse empty directories, links, mixed-case alternatives and mods.
        auto compatible=[&](bool& hasSerum) {
            hasSerum=false;
            if (!fs::is_directory(fs::symlink_status(game)) ||
                !fs::is_directory(fs::symlink_status(modules))) return false;
            for (const auto& file:fs::directory_iterator(game)) {
                if (lower(file.path().extension())==".mod") return false;
                if (lower(file.path())!="override") continue;
                if (file.path().filename()!="Override" || !fs::is_directory(file.symlink_status()))
                    return false;
                for (const auto& entry:fs::directory_iterator(file.path())) {
                    if (entry.path().filename()!="hasserum.ncs" ||
                        !fs::is_regular_file(entry.symlink_status()) ||
                        !matches(entry.path(),"8f01c6dd1c042300130d6e804ff508513946be3ca1d4e892a827b0df60fdf766"))
                        return false;
                    hasSerum=true;
                }
                if (!hasSerum) return false;
            }
            // This release has 117 pairs of module and script archives.
            std::set<std::string> archives;
            for (const auto& entry:fs::directory_iterator(modules)) {
                if (lower(entry.path().extension())!=".rim" ||
                    !fs::is_regular_file(entry.symlink_status()) ||
                    !archives.insert(lower(entry.path().stem())).second ||
                    archives.size()>234) return false;
            }
            for (const auto& name:archives) {
                const bool scripts=name.size()>2 && name.compare(name.size()-2,2,"_s")==0;
                if (!archives.count(scripts ? name.substr(0,name.size()-2) : name+"_s"))
                    return false;
            }
            return true;
        };
        bool hasSerum=false;
        if (!compatible(hasSerum)) {
            report("skipped, existing override or custom module left unchanged");
            return false;
        }
        static constexpr struct { const char* file; const char* sha; } stock[]={
            {"swkotor.exe","9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435"},
            {"dialog.tlk","85092f38c3d70592c3d58e6494c1d08b8c3bde436df08a06f927e6bcea094212"},
            {"chitin.key","2029ec1ee3f0e78a951320a7d9e3cfd0c21fc7ad6ec875e5de59a75f1c62df98"},
            {"patch.erf","0eecf9f93bd5487189582d355f23fc861b7c71f693555e00dbc34ec9d8481364"},
            {"modules/end_m01aa.rim","d5cfd6d3f3d5b1057c3e07de7813ac6d8aa55664c076e36f5fe7d19a690810fb"},
            {"modules/end_m01aa_s.rim","6063d0f4c44f622f66203bbef6e8974a8a9fa937745eaebe3b6b17447e3eb133"},
            {"modules/tar_m04aa.rim","c14fc8f54658947fbbbf9fe5ea9129650ee887c627a7b0dd05a60331a76e3368"},
            {"modules/tar_m04aa_s.rim","a6b95550c51d3a43323bce67cd24bb02241a13f430705d12f3fd95b9192e6eab"}
        };
        for (const auto& entry:stock) {
            const auto path=game/entry.file;
            if (!fs::is_regular_file(fs::symlink_status(path)) || !matches(path,entry.sha)) {
                report("skipped, retail files not matched"); return false;
            }
        }
        // Entry 168 in this exact archive. Check both DelayCommand instructions
        // (NCS big-endian CONSTF followed by ACTION 7 with two arguments).
        std::array<char,560> bytes{};
        std::ifstream rim(modules/"end_m01aa_s.rim",std::ios::binary);
        if (!rim.seekg(695480).read(bytes.data(),bytes.size()) ||
            std::memcmp(bytes.data()+268,"\x04\x04\x3e\xcc\xcc\xcd\x05\0\0\x07\x02",11) ||
            std::memcmp(bytes.data()+359,"\x04\x04\x3d\xcc\xcc\xcd\x05\0\0\x07\x02",11)) {
            report("skipped, unexpected cutscene timing"); return false;
        }
        const auto folder=game/(".k1-boarding-"+std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto file=folder/"k_pend_cut2_2.ncs";
        if (!fs::create_directory(folder)) {
            report("skipped, staging directory busy"); return false;
        }
        struct Cleanup {
            const fs::path& file;
            const fs::path& folder;
            bool active=true;
            ~Cleanup() {
                if (!active) return;
                std::error_code ec;
                fs::remove(file,ec);
                fs::remove(folder,ec);
            }
        } cleanup{file,folder};
        auto stage=[&](const char* hash) {
            std::ofstream out(file,std::ios::binary);
            out.write(bytes.data(),bytes.size());
            out.close();
            return out && matches(file,hash);
        };
        if (!stage("6e5360f8c08b60940bb95bf43200621dce3f04cc8946213b4b5a425a589e86c1")) {
            report("skipped, unexpected source script"); return false;
        }
        std::memset(bytes.data()+270,0,4); // 0.4f -> 0.0f
        bool stillHasSerum=false;
        if (!stage("37c6b0c4cc3d249060e99134719a4b159c25b69b4f1492b1c42bf785a740e079") ||
            !compatible(stillHasSerum) || hasSerum!=stillHasSerum) {
            report("skipped, verification failed or installation changed"); return false;
        }
        if (hasSerum) {
            // Default copy_file refuses to replace any existing destination.
            if (!fs::copy_file(file,overrides/file.filename())) {
                report("skipped, could not add local script"); return false;
            }
        } else {
            fs::rename(folder,overrides);
            cleanup.active=false;
        }
        report("installed local cutscene timing adjustment");
        return true;
    } catch (...) {
        report("skipped, could not safely install local script");
        return false;
    }
}
}
