// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <ostream>
#include <string>

namespace k1pc {
// The global galaxy map script requests "5_9" as the second movie
// before STUNT_42 and STUNT_44. Leave the retail movie and script intact.
template<class DigestMatches>
bool repairTravelMovie(const std::filesystem::path& game, std::ostream& log,
                       DigestMatches matches) noexcept {
    namespace fs=std::filesystem;
    auto report=[&](const char* message) noexcept {
        try { log<<"Travel movie: "<<message<<std::endl; } catch (...) {}
    };
    try {
        const auto movies=game/"movies";
        const auto src=movies/"05_9.bik", dst=movies/"5_9.bik";
        const auto scripts=game/"data/scripts.bif";
        constexpr auto original="8e3a51edb2c524feae18c38029a5b4f7d5b4db6760710a12a4c1d3fa4e82ec09";
        if (!fs::is_directory(fs::symlink_status(game)) ||
            !fs::is_directory(fs::symlink_status(movies)) ||
            !fs::is_directory(fs::symlink_status(game/"data"))) return false;
        // Skip an existing file even on a case-sensitive host.
        for (const auto& entry : fs::directory_iterator(movies)) {
            auto name=entry.path().filename().string();
            for (auto& c:name) if (c>='A' && c<='Z') c=char(c-'A'+'a');
            if (name=="5_9.bik") return false;
        }
        if (!fs::is_regular_file(fs::symlink_status(src)) ||
            !fs::is_regular_file(fs::symlink_status(scripts)) ||
            !matches(scripts,"36b887e373bb47e039f8c20ec57196edf6e3a3333a9b230689279c08de42346c") ||
            !matches(src,original)) {
            report("skipped, unrecognized script archive or movie"); return false;
        }
        const auto stage=game/(".k1-movie-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto copy=stage/"5_9.bik";
        if (!fs::create_directory(stage)) return false;
        struct Cleanup {
            const fs::path& folder;
            const fs::path& file;
            ~Cleanup() {
                std::error_code ec;
                fs::remove(file,ec);
                fs::remove(folder,ec);
            }
        } cleanup{stage,copy};
        if (!fs::copy_file(src,copy) || !matches(copy,original)) {
            report("skipped, copy failed verification"); return false;
        }
        // Publish a complete movie without replacing an existing file.
#ifdef _WIN32
        if (::_wrename(copy.c_str(),dst.c_str())!=0) {
            report("skipped, could not add local movie"); return false;
        }
#else
        fs::create_hard_link(copy,dst);
#endif
        report("installed local 5_9.bik from the original 05_9.bik");
        return true;
    } catch (...) {
        report("skipped, could not install movie alias");
        return false;
    }
}
}
