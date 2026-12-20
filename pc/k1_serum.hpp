// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <string>

namespace k1pc {
// Stock English GOG 1.03 only. Both infected outcasts use a short,
// otherwise absent condition name on the return-after-refusal reply.
// Install a local alias for their existing inventory check. Leave all
// retail assets, saves and existing overrides alone.
template<class DigestMatches>
bool repairSerumHook(const std::filesystem::path& game, std::ostream& log,
                     DigestMatches matches) noexcept {
    namespace fs=std::filesystem;
    fs::path stage;
    bool created=false;
    auto report=[&](const char* reason) noexcept {
        try { log<<"Taris serum check: "<<reason<<std::endl; } catch (...) {}
    };
    try {
        if (!fs::is_directory(fs::symlink_status(game)) ||
            !fs::is_directory(fs::symlink_status(game/"modules"))) {
            report("skipped, unexpected game directory"); return false;
        }
        auto lower=[](const fs::path& path) {
            auto name=path.filename().string();
            for (char& c : name) if (c>='A' && c<='Z') c=char(c-'A'+'a');
            return name;
        };
        for (const auto& file : fs::directory_iterator(game)) {
            if (lower(file.path())=="override") {
                report("existing Override left unchanged"); return false;
            }
        }
        for (const auto& file : fs::directory_iterator(game/"modules")) {
            if (lower(file.path().extension())==".mod") {
                report("skipped, modified modules"); return false;
            }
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
        // Stage outside the search path. Renaming the whole directory cannot
        // replace a file inside a preexisting Override, even after a race.
        stage=game/(".k1-serum-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!fs::create_directory(stage)) {
            report("skipped, staging folder busy"); return false;
        }
        created=true;
        const auto alias=stage/"hasserum.ncs";
        std::ofstream out(alias,std::ios::binary);
        out.write(code.data(),code.size());
        out.close();
        if (out && matches(alias,"8f01c6dd1c042300130d6e804ff508513946be3ca1d4e892a827b0df60fdf766")
                && !fs::exists(fs::symlink_status(game/"Override"))) {
            fs::rename(stage,game/"Override");
            report("installed original inventory condition for both infected outcasts");
            return true;
        }
    } catch (...) {}
    if (created) {
        try {
            std::error_code ec;
            fs::remove(stage/"hasserum.ncs",ec);
            fs::remove(stage,ec);
        } catch (...) {}
    }
    report("skipped, could not safely install the condition");
    return false;
}
}
