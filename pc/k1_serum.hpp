// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "k1_quests.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <set>
#include <string>

namespace k1pc {
namespace override_detail {
namespace fs=std::filesystem;
using Installed=std::set<fs::path>;

// An empty result means Override is absent. Only exact filenames and
// digests from this release may share a directory with a restored file.
template<class DigestMatches>
bool inspect(const fs::path& game,Installed& found,DigestMatches& matches) {
    const auto modules=game/"modules";
    if (!fs::is_directory(fs::symlink_status(game)) ||
        !fs::is_directory(fs::symlink_status(modules))) return false;
    auto lower=[](const fs::path& path) {
        auto name=path.filename().string();
        for (char& c:name) if (c>='A' && c<='Z') c=char(c-'A'+'a');
        return name;
    };
    for (const auto& file:fs::directory_iterator(game)) {
        if (lower(file.path().extension())==".mod") return false;
        if (lower(file.path())!="override") continue;
        if (file.path().filename()!="Override" || !fs::is_directory(file.symlink_status()))
            return false;
        for (const auto& entry:fs::directory_iterator(file.path())) {
            if (!fs::is_regular_file(entry.symlink_status())) return false;
            const auto name=entry.path().filename();
            const char* digest=nullptr;
            for (const auto& asset:quest_detail::existing)
                if (name==asset.file) digest=asset.hash;
            for (const auto& change:quest_detail::changes)
                if (name==change.file) digest=change.result;
            if (!digest || !matches(entry.path(),digest)) return false;
            found.insert(name);
        }
        if (found.empty()) return false;
    }
    // This release has at most 117 pairs of module and script archives.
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
}

// Windows CRT rename refuses an existing target. POSIX rename replaces
// it, so make an exclusive link there and let the caller unlink the stage.
inline bool publish(const fs::path& file,const fs::path& destination) {
#ifdef _WIN32
    return ::_wrename(file.c_str(),destination.c_str())==0;
#else
    fs::create_hard_link(file,destination);
    return true;
#endif
}
}

// Stock English GOG 1.03 only. Both infected outcasts use a short,
// otherwise absent condition name on the return-after-refusal reply.
// Install a local alias for their existing inventory check. Leave all
// retail assets, saves and existing overrides alone.
template<class DigestMatches>
bool repairSerumHook(const std::filesystem::path& game, std::ostream& log,
                     DigestMatches matches) noexcept {
    namespace fs=std::filesystem;
    fs::path stage;
    bool created=false,installed=false;
    auto report=[&](const char* reason) noexcept {
        try { log<<"Taris serum check: "<<reason<<std::endl; } catch (...) {}
    };
    try {
        override_detail::Installed before;
        if (!override_detail::inspect(game,before,matches)) {
            report("skipped, existing override or custom module left unchanged"); return false;
        }
        if (before.count("hasserum.ncs")) {
            report("verified existing inventory condition"); return false;
        }
        static constexpr struct { const char* name; const char* digest; } stock[] = {
            {"swkotor.exe","9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435"},
            {"dialog.tlk","85092f38c3d70592c3d58e6494c1d08b8c3bde436df08a06f927e6bcea094212"},
            {"chitin.key","2029ec1ee3f0e78a951320a7d9e3cfd0c21fc7ad6ec875e5de59a75f1c62df98"},
            {"patch.erf","0eecf9f93bd5487189582d355f23fc861b7c71f693555e00dbc34ec9d8481364"},
            {"modules/tar_m04aa.rim","c14fc8f54658947fbbbf9fe5ea9129650ee887c627a7b0dd05a60331a76e3368"},
            {"modules/tar_m04aa_s.rim","a6b95550c51d3a43323bce67cd24bb02241a13f430705d12f3fd95b9192e6eab"}
        };
        for (const auto& expected : stock) {
            const auto file=game/expected.name;
            if (!fs::is_regular_file(fs::symlink_status(file)) || !matches(file,expected.digest)) {
                report("skipped, original game data not matched"); return false;
            }
        }
        // Entry 110 of this exact RIM is k_ptar_hasserum.ncs.
        std::array<char,113> code{};
        std::ifstream source(game/"modules/tar_m04aa_s.rim",std::ios::binary);
        if (!source.seekg(236424).read(code.data(),code.size())) {
            report("skipped, original condition unavailable"); return false;
        }
        // Stage outside the search path and recheck the full set before publishing.
        stage=game/(".k1-serum-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!fs::create_directory(stage)) {
            report("skipped, staging folder busy"); return false;
        }
        created=true;
        const auto alias=stage/"hasserum.ncs";
        std::ofstream out(alias,std::ios::binary);
        out.write(code.data(),code.size());
        out.close();
        override_detail::Installed current;
        if (out && matches(alias,"8f01c6dd1c042300130d6e804ff508513946be3ca1d4e892a827b0df60fdf766")
                && override_detail::inspect(game,current,matches) && current==before) {
            if (before.empty()) {
                fs::rename(stage,game/"Override");
                created=false;
                installed=true;
            } else {
                installed=override_detail::publish(alias,game/"Override"/"hasserum.ncs");
            }
        }
    } catch (...) {}
    if (created) {
        try {
            std::error_code ec;
            fs::remove(stage/"hasserum.ncs",ec);
            fs::remove(stage,ec);
        } catch (...) {}
    }
    report(installed ? "installed original inventory condition for both infected outcasts" :
                       "skipped, could not safely install the condition");
    return installed;
}
}
