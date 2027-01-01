// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace k1::bundle {
// The supported English PC 1.03 campaign loads both <id>.rim and
// <id>_s.rim. Extra modules are allowed. Keep these identifiers independent
// of the mounted folder so missing pairs can be detected at first launch.
inline constexpr const char* campaign_modules[] = {
    "danm13","danm14aa","danm14ab","danm14ac","danm14ad","danm14ae",
    "danm15","danm16","ebo_m12aa","ebo_m40aa","ebo_m40ad","ebo_m41aa",
    "ebo_m46ab","end_m01aa","end_m01ab","kas_m22aa","kas_m22ab","kas_m23aa",
    "kas_m23ab","kas_m23ac","kas_m23ad","kas_m24aa","kas_m25aa","korr_m33aa",
    "korr_m33ab","korr_m34aa","korr_m35aa","korr_m36aa","korr_m37aa","korr_m38aa",
    "korr_m38ab","korr_m39aa","lev_m40aa","lev_m40ab","lev_m40ac","lev_m40ad",
    "liv_m99aa","m12ab","manm26aa","manm26ab","manm26ac","manm26ad",
    "manm26ae","manm26mg","manm27aa","manm28aa","manm28ab","manm28ac",
    "manm28ad","sta_m45aa","sta_m45ab","sta_m45ac","sta_m45ad","stunt_00",
    "stunt_03a","stunt_06","stunt_07","stunt_12","stunt_14","stunt_16",
    "stunt_18","stunt_19","stunt_31b","stunt_34","stunt_35","stunt_42",
    "stunt_44","stunt_50a","stunt_51a","stunt_54a","stunt_55a","stunt_56a",
    "stunt_57","tar_m02aa","tar_m02ab","tar_m02ac","tar_m02ad","tar_m02ae",
    "tar_m02af","tar_m03aa","tar_m03ab","tar_m03ad","tar_m03ae","tar_m03af",
    "tar_m03mg","tar_m04aa","tar_m05aa","tar_m05ab","tar_m08aa","tar_m09aa",
    "tar_m09ab","tar_m10aa","tar_m10ab","tar_m10ac","tar_m11aa","tar_m11ab",
    "tat_m17aa","tat_m17ab","tat_m17ac","tat_m17ad","tat_m17ae","tat_m17af",
    "tat_m17ag","tat_m17mg","tat_m18aa","tat_m18ab","tat_m18ac","tat_m20aa",
    "unk_m41aa","unk_m41ab","unk_m41ac","unk_m41ad","unk_m42aa","unk_m43aa",
    "unk_m44aa","unk_m44ab","unk_m44ac",
};
}
