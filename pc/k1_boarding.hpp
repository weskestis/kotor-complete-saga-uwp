// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <set>
#include <string>

namespace k1pc {
// Each boarding script can leave the camera waiting for a scripted death.
// Keep the original attacks and add a delayed check of the individual actor.
// Derive both scripts only from this installation's verified GOG 1.03 RIM.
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
        // Entries 167 and 168 of this exact RIM. The local stack slots
        // of the two actors differ, as do the source and result hashes.
        static constexpr struct {
            const char* file;
            std::streamoff offset;
            std::size_t size;
            int actor;
            const char* source;
            const char* result;
        } scripts[]={
            {"k_pend_cut2_1.ncs",694972,492,-4,
             "1613c4f39a4e2a62c8274376091c6714c99b1c8549b68ba97b63934881e96944",
             "c452f5501d59fee2f4e852a17d4ce6c5f1d3a09b65da52910450c95f58ef05aa"},
            {"k_pend_cut2_2.ncs",695480,560,-16,
             "6e5360f8c08b60940bb95bf43200621dce3f04cc8946213b4b5a425a589e86c1",
             "315f3ddffae6129ec132e7b34bb7325f9102f065d009eae3cfbb410dfa53b3f7"}
        };
        constexpr std::size_t extra=109;
        // Never adopt an empty, linked, custom or differently cased Override.
        // Recognize each exact guard independently so an interrupted installation
        // alongside the Taris alias can finish without replacing either file.
        struct Existing {
            bool serum=false;
            std::array<bool,2> guard{};
            bool any() const { return serum || guard[0] || guard[1]; }
        };
        auto compatible=[&](Existing& found) {
            if (!fs::is_directory(fs::symlink_status(game)) ||
                !fs::is_directory(fs::symlink_status(modules))) return false;
            for (const auto& file:fs::directory_iterator(game)) {
                if (lower(file.path().extension())==".mod") return false;
                if (lower(file.path())!="override") continue;
                if (file.path().filename()!="Override" || !fs::is_directory(file.symlink_status()))
                    return false;
                for (const auto& entry:fs::directory_iterator(file.path())) {
                    if (!fs::is_regular_file(entry.symlink_status())) return false;
                    if (entry.path().filename()=="hasserum.ncs") {
                        if (!matches(entry.path(),"8f01c6dd1c042300130d6e804ff508513946be3ca1d4e892a827b0df60fdf766"))
                            return false;
                        found.serum=true;
                        continue;
                    }
                    const auto i=entry.path().filename()==scripts[0].file ? 0 : 1;
                    if (entry.path().filename()!=scripts[i].file || entry.file_size()!=scripts[i].size+extra ||
                        !matches(entry.path(),scripts[i].result)) return false;
                    found.guard[i]=true;
                }
                if (!found.any()) return false;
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
                const bool isScript=name.size()>2 && name.compare(name.size()-2,2,"_s")==0;
                if (!archives.count(isScript ? name.substr(0,name.size()-2) : name+"_s"))
                    return false;
            }
            return true;
        };
        Existing installed;
        if (!compatible(installed)) {
            report("skipped, existing override or custom module left unchanged");
            return false;
        }
        if (installed.guard[0] && installed.guard[1]) {
            report("verified both existing local cutscene guards"); return false;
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
        const auto folder=game/(".k1-boarding-"+std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::array<fs::path,2> files={folder/scripts[0].file,folder/scripts[1].file};
        if (!fs::create_directory(folder)) {
            report("skipped, staging directory busy"); return false;
        }
        struct Cleanup {
            const std::array<fs::path,2>& files;
            const fs::path& folder;
            bool active=true;
            ~Cleanup() {
                if (!active) return;
                std::error_code ec;
                for (const auto& file:files) fs::remove(file,ec);
                fs::remove(folder,ec);
            }
        } cleanup{files,folder};
        auto stage=[&](const fs::path& file,const std::string& code,const char* hash) {
            std::ofstream out(file,std::ios::binary);
            out.write(code.data(),static_cast<std::streamsize>(code.size()));
            out.close();
            return out && matches(file,hash);
        };
        auto word=[](std::uint32_t value) {
            std::string bytes(4,'\0');
            for (int i=3;i>=0;--i,value>>=8) bytes[i]=static_cast<char>(value&255);
            return bytes;
        };
        std::array<std::string,2> source;
        std::ifstream rim(modules/"end_m01aa_s.rim",std::ios::binary);
        for (std::size_t i=0;i<files.size();++i) {
            const auto& script=scripts[i];
            auto& code=source[i];
            code.resize(script.size);
            if (!rim.seekg(script.offset).read(code.data(),static_cast<std::streamsize>(code.size())) ||
                code.compare(0,13,"NCS V1.0B"+word(static_cast<std::uint32_t>(script.size))) ||
                code.compare(code.size()-8,8,"\x1b\0\xff\xff\xff\xf0\x20\0",8) ||
                !stage(files[i],code,script.source)) {
                report("skipped, unexpected source script"); return false;
            }
        }
        // Move the second actor's protection removal ahead of the 0.1s hit.
        if (source[1].compare(268,11,"\x04\x04\x3e\xcc\xcc\xcd\x05\0\0\x07\x02",11) ||
            source[1].compare(359,11,"\x04\x04\x3d\xcc\xcc\xcd\x05\0\0\x07\x02",11)) {
            report("skipped, unexpected cutscene timing"); return false;
        }
        source[1].replace(270,4,word(0));
        // Reuse the first script's STORE_STATE and EffectDeath block. The
        // effect pushes a float before reading the actor, one word deeper.
        const auto& first=source[0];
        const auto state=first.substr(212,10);
        const auto duration=first.substr(228,6);
        const auto effect=first.substr(242,30);
        auto copyActor=[&](int offset) {
            return "\x03\x01"+word(static_cast<std::uint32_t>(offset))+std::string("\0\x04",2);
        };
        auto jump=[&](char op,std::uint32_t offset) {
            return std::string(1,op)+'\0'+word(offset);
        };
        auto action=[&](unsigned char id,char count) {
            return std::string("\x05\0\0",3)+static_cast<char>(id)+count;
        };
        for (std::size_t i=0;i<files.size();++i) {
            const auto& script=scripts[i];
            auto code=source[i];
            // DelayCommand(3.0). Both branches return without applying any
            // effect if the original hit already worked or the actor is gone.
            auto guard=state+jump(29,88);
            guard+=copyActor(script.actor)+action(42,1)+jump(31,67); // !GetIsObjectValid
            guard+=copyActor(script.actor)+action(140,1)+jump(37,48); // GetIsDead
            guard+=duration+copyActor(script.actor-4)+effect;
            guard+="\x04\x04"+word(0x40400000)+action(7,2);
            code.insert(code.size()-8,guard); // before MOVSP and RETN
            code.replace(9,4,word(static_cast<std::uint32_t>(code.size())));
            if (guard.size()!=extra || !stage(files[i],code,script.result)) {
                report("skipped, guard verification failed"); return false;
            }
        }
        for (std::size_t i=0;i<files.size();++i) {
            if (installed.guard[i]) continue;
            Existing current;
            if (!compatible(current) || current.serum!=installed.serum || current.guard!=installed.guard) {
                report("skipped, installation changed"); return false;
            }
            if (!installed.any()) {
                fs::rename(folder,overrides); // publish both together
                cleanup.active=false;
                break;
            }
            // Publish a complete file without overwriting a concurrent mod.
            // Windows CRT rename refuses an existing target. POSIX rename
            // replaces it, so use an exclusive link and unlink the stage there.
            const auto destination=overrides/scripts[i].file;
#ifdef _WIN32
            if (::_wrename(files[i].c_str(),destination.c_str())!=0) {
                report("skipped, could not add local script"); return false;
            }
#else
            fs::create_hard_link(files[i],destination);
#endif
            installed.guard[i]=true;
        }
        report("installed local cutscene timing adjustment and both delayed guards");
        return true;
    } catch (...) {
        report("skipped, could not safely install local script");
        return false;
    }
}
}
