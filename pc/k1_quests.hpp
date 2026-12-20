// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <ostream>
#include <set>
#include <string>

namespace k1pc {
namespace quest_detail {
struct Change {
    const char* file;
    const char* archive;
    std::streamoff offset;
    size_t bytes;
    const char* result;
};
// Publish the first-match condition last. An interrupted update thus keeps
// the original catch-all path until all of the later responses are present.
inline constexpr Change changes[]={
    {"k_pdan_murder62.ncs","data/scripts.bif",2066519,114,
     "6298e6bddfb11234108fda34883a19734e75f7c3f3bbd550377c9f0438a9903a"},
    {"k_pdan_murder58.ncs","data/scripts.bif",2065519,114,
     "65c9433cfadf3ac597fef23ca0d911cbb236300c3448f0251fd9db519fffc82a"},
    {"k_pdan_murder57.ncs","data/scripts.bif",2065269,114,
     "c40a124e12149bf98407fc67ea2f6331ef16d5b1a32d67ebc735c1b999f005cd"},
    {"k_pdan_murder56.ncs","data/scripts.bif",2065019,114,
     "1125b375482cbeffe22fb88929ed20c286b7461e4608df4d8acc3e3273ef03e6"},
    {"k_ptar_janicemb.ncs","modules/tar_m02ab_s.rim",202400,155,
     "0b27e37436a3d15d87147723f6999440ea2d328ff8b8c54ebf542369cd6244a9"},
    {"dan14_bolook.dlg","modules/danm14ac_s.rim",43544,258569,
     "828f8350badfe13189e8250692df3903d52a4bbb8618f42e9655bc7e9f14fa35"},
    {"k_pdan_deeshunt.ncs","modules/danm13_s.rim",1278996,53,
     "e543696585f953ee768cace5371c9870b7df9e63a35e823ff480b311e03c4e66"},
    {"k_pdan_deeshuntx.ncs","modules/danm13_s.rim",1279068,113,
     "5d2c653ed653e45627642dea1fb22e481e92fe84b1219edb50933c340c9d5796"},
    {"k_pdan_deeshunty.ncs","modules/danm13_s.rim",1279200,113,
     "9652300b45fdcffe79a16cb60b7d7fbfe70c950ca6c919af79380ca1e9c3ae94"},
    {"k_ptar_vulkspic0.ncs","modules/tar_m10ab_s.rim",80380,51,
     "e1aae57c40e686fe89dea227ed587aa103622687ebe47b4b58aa713822b16dd7"},
    {"k_ptar_vulkspic1.ncs","modules/tar_m10ab_s.rim",80448,51,
     "e543696585f953ee768cace5371c9870b7df9e63a35e823ff480b311e03c4e66"},
    {"k_ptar_vulkspic2.ncs","modules/tar_m10ab_s.rim",80516,206,
     "da60a13cbbd5c587b9283a3adbfa1e27f3005d7d80538ba5d7b3075499a610da"},
    {"k_ptar_vulkspica.ncs","modules/tar_m10ab_s.rim",80740,111,
     "9652300b45fdcffe79a16cb60b7d7fbfe70c950ca6c919af79380ca1e9c3ae94"},
    {"k_ptat_daysogone.ncs","modules/tat_m17aa_s.rim",57900,168,
     "666694ea5eacf9da878ac2245dfd929b61dc791e113f0b513eb61dcf57cc0f7f"},
    {"k_pkas_givehilt.ncs","modules/kas_m23ad_s.rim",585184,94,
     "cbd4cd03f9f64be3c09fb55de95a055e7ec5a16f2c2d28f307086fc7032d10ee"},
    {"k_pkas_fixsword.ncs","modules/kas_m25aa_s.rim",727740,173,
     "1ff1e0a42fdc4fe278ac2d917240104bdb97f51b1791417e698ed9c39a10435c"},
    {"g_i_gauntlet006.uti","data/templates.bif",714090,974,
     "138b6f3d661520053093403005894b4593ae795c52f0391d5b9569b16b032785"},
    {"g_w_sonicrfl003.uti","data/templates.bif",1406792,1152,
     "4dc58c864d665b0b29311e48a573f6c4b763e5450aa5b6004d94c88c36cb3b7f"},
    {"k_pebo_hawkhit.ncs","modules/M12ab_s.rim",2704,981,
     "358203634b0a149668de5acedaeb7362001f6a91a0c31845e1694e7e714fa9bc"}
};
inline constexpr struct Asset { const char* file; const char* hash; } existing[]={
    {"hasserum.ncs","8f01c6dd1c042300130d6e804ff508513946be3ca1d4e892a827b0df60fdf766"},
    {"k_pend_cut2_1.ncs","c452f5501d59fee2f4e852a17d4ce6c5f1d3a09b65da52910450c95f58ef05aa"},
    {"k_pend_cut2_2.ncs","315f3ddffae6129ec132e7b34bb7325f9102f065d009eae3cfbb410dfa53b3f7"}
}, stock[]={
    {"modules/danm13.rim","6bb66ea34336f56388f235b14d0ed6cb5d39868b89d5579a24a0a65e13cf0d3d"},
    {"modules/danm13_s.rim","de5c5cc209dd727ec57b46469c6656460709cd4cab1a82d1c4d218ba30c5436f"},
    {"modules/tar_m10ab.rim","29b7faf1517125d6e2c4f8b1180f8cdb6b7fd3b5a46e74f943a8461f51efe77c"},
    {"modules/tar_m10ab_s.rim","802aa6496f6fa4a8b9d1812502d491b9370ef9a6f1a65af43e14278f5df111d2"},
    {"modules/tat_m17aa.rim","02a0650db7f252b474a10c09355f7c05ad05e11e3cd6c03944463442f064386d"},
    {"modules/tat_m17aa_s.rim","09b7dd41727bbcda4652fed02b23e1e20aa3d6fa02a796931369356471aba102"},
    {"swkotor.exe","9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435"},
    {"chitin.key","2029ec1ee3f0e78a951320a7d9e3cfd0c21fc7ad6ec875e5de59a75f1c62df98"},
    {"dialog.tlk","85092f38c3d70592c3d58e6494c1d08b8c3bde436df08a06f927e6bcea094212"},
    {"patch.erf","0eecf9f93bd5487189582d355f23fc861b7c71f693555e00dbc34ec9d8481364"},
    {"data/scripts.bif","36b887e373bb47e039f8c20ec57196edf6e3a3333a9b230689279c08de42346c"},
    {"data/2da.bif","0ecead8ae591dcc6d806a6f36a05b786fc7287e585809f13ca860aa525b027bf"},
    {"modules/danm14ac.rim","28580f1f7ba943eb72c16b5d1ea4bfd84de88d3d37d3aa4403f2f7d771764810"},
    {"modules/danm14ac_s.rim","5bf79be59f3aa1ed74c55e909dd7ab03e9c6a7ed84b2131d71865f77d277d768"},
    {"modules/tar_m02ab.rim","52acbe52d135169c9bf38813d2b5c6ebc459b7fec4fa46a5ef2630cfd2752a53"},
    {"modules/tar_m02ab_s.rim","fb87161c2f09ddde6089197fc5cd8b9fb87ba8217cf67795843c2b8a5286a5e0"},
    {"data/templates.bif","815c3499773fd83c5fb0a6630166dc4aadab8484b73778ff6f875abacb43bd2b"},
    {"modules/kas_m23ad.rim","7128bb54659381b81a770be9717663a7b0de09252402a39254bd99e35fb1a15c"},
    {"modules/kas_m23ad_s.rim","0303410a80c08a8eed41c2ecbafca3bf5d11bb234ca058d0135cb31d89225d17"},
    {"modules/kas_m25aa.rim","78628bd3d4c58eda9001a9b50eeb93f3dd60a81c3c0335a62cc45ea72de9344f"},
    {"modules/kas_m25aa_s.rim","39af39665628dad563188fc6d6a8c78f892f18988df84d83bb755f0403916799"},
    {"modules/manm26ae.rim","962ea783d79902246aff42bdb6feed538b9373b502e4aaf8f3a31d605bacb9ff"},
    {"modules/manm26ae_s.rim","cec22041c9a03d39a91f6c65e47154ed25f5b4725539bf72bcf638508a2c92a2"},
    {"modules/M12ab.rim","17014c8041e2e06cd1c0039ed94f879b0deeb641e79cd7931f0ac03bbc1a8836"},
    {"modules/M12ab_s.rim","2959b4ce6443ece5e2cdc9d7817fa10f411d421863d236c4f65aa43d0f0e7478"}
};
inline bool fix(size_t index,std::string& data) {
    if (index>=std::size(changes) || data.size()!=changes[index].bytes) return false;
    if (index<4) {
        // Read the number incremented by k_pdan_murder63. The first two
        // complaints warn the player, the third offers one last persuasion
        // attempt. If that succeeds, a fourth complaint takes the existing
        // terminal branch. The retail checks leave counts 3 to 5 uncovered.
        if (data.compare(45,5,"\x05\x00\x02\x42\x01",5)!=0 || data[56]!=11) return false;
        data[48]=68; // GetGlobalNumber (580) instead of GetGlobalBoolean (578)
        if (index==0) {
            if (data[55]!=6) return false;
            data[55]=3;
            data[56]=13; // GEQ
        }
    } else if (index==4) {
        // Match the flag written by k_ptar_janicembx. Shortening the
        // literal changes the NCS size and one enclosing conditional jump.
        if (data.compare(71,13,"tar_janicesmb")!=0 || static_cast<unsigned char>(data[12])!=155 ||
            data[66]!=38 || data[70]!=13) return false;
        data.erase(81,1);
        data[12]=static_cast<char>(154);
        data[66]=37;
        data[70]=12;
    } else if (index==5) {
        // These four terminal failures remove the suspects
        // and quest giver. Reuse the existing failure descriptors (Quest
        // and QuestEntry=99) in place of an empty Quest and a blank editor
        // Comment on each entry. Preserve the rest of the dialogue verbatim.
        for (size_t pos : {34556,44756,54404,63224}) {
            data.replace(pos,12,data,43376,12);
            data.replace(pos+24,12,data,43388,12);
        }
    } else if (index>=6 && index<=12) {
        // The original globals have no entry in the game's global catalog.
        // Each check and its writes belong to the same conversation owner.
        // Use that character's plot Boolean 9, with no changes to save schemas.
        const bool deesra=index<9;
        const bool setter=index==6 || (index>=9 && index<=11);
        const size_t start=setter ? 27 : 25;
        const std::string name=deesra ? "Dan_Deesra_Hunt" : "Tar_VulkSpice";
        if (data.compare(start+4,name.size(),name)!=0 ||
            static_cast<unsigned char>(data[12])!=data.size()) return false;
        if (index==11) {
            // Only "waiting for spice" (state 1) is queried in the game.
            // Both decline (0) and delivery (2) clear the pending flag.
            if (data[26]!=2) return false;
            data[26]=0;
        }
        // CONSTI 9, CONSTO OBJECT_SELF, GetLocalBoolean / SetLocalBoolean.
        std::string call("\x04\x03\0\0\0\x09\x04\x06\0\0\0\0\x05\0\x02",15);
        call+=static_cast<char>(setter ? 0xa8 : 0xa7);
        call+=static_cast<char>(setter ? 3 : 2);
        data.replace(start,name.size()+9,call);
        if (index==8 || index==12) {
            // GetLocalBoolean returns a bit mask (512 for bit 9).
            // Compare against zero instead of requiring the value 1.
            if (data[47]!=1 || data[48]!=11) return false;
            data[47]=0;
            data[48]=14;
        }
        data[12]=static_cast<char>(data.size());
    } else if (index==13) {
        // Anchorhead. A blocked walking action could keep the screen black
        // until Dayso reaches an invisible off-screen destination. Jump over
        // only that action (101 to 126). Leave the existing fade, timed
        // conversation resume, normal exit and quest cleanup in place.
        if (data.compare(101,6,"\x04\x04\x3f\x80\0\0",6)!=0) return false;
        data.replace(101,6,"\x1d\0\0\0\0\x19",6);
    } else if (index==14) {
        // Chuundar's own archive contains only the kas25 version. It is
        // also the tag looked up by the beast's assembly conversation.
        if (data.compare(60,15,"kas23_swordhilt")!=0) return false;
        data[64]='5';
    } else if (index==15) {
        // When assembling at the beast the blade is still in the beast.
        // Consume the carried hilt. No branch spans the shorter string.
        if (data[47]!=16 || data.compare(48,16,"kas25_swordblade")!=0 ||
            static_cast<unsigned char>(data[12])!=173) return false;
        data.replace(48,16,"kas25_swordhilt");
        data[47]=15;
        data[12]=static_cast<char>(data.size());
    } else if (index==16 || index==17) {
        // Permit only the stock item bytes, verified again before publish.
        // A global k_pman_temp01 override would mask three unrelated actions.
        if (data.compare(0,8,"UTI V3.2")!=0) return false;
    } else if (index==18) {
        // The minigame assigns new follower IDs on each visit, but the
        // scheduler requires a valid world object. Run the original defeat
        // sequence on the named placeable used by its first visual effect.
        if (data[468]!=1 || data[499]!=16 ||
            data.compare(444,5,"\x05\0\x02\x64\0",5)!=0 ||
            data.compare(625,2,"\x2c\x10",2)!=0 ||
            data.compare(657,9,"Invisible")!=0 ||
            data.compare(910,5,"\x05\0\x02\x34\x01",5)!=0) return false;
        auto offset=[](int value) {
            const auto v=static_cast<unsigned>(value);
            std::string word(4,'\0');
            for (unsigned i=0;i<4;++i) word[3-i]=static_cast<char>((v>>(8*i))&255u);
            return word;
        };
        // STORE_STATE captures the two current locals. Jump past the
        // enclosed effect, fade and story/simulation actions, then call
        // AssignCommand(GetObjectByTag("Invisible",0), savedAction).
        std::string code=data.substr(0,635);
        code.append("\x1d\0",2).append(offset(985-635));
        code.append(data,625,342).append("\x20\0",2);
        code.append(data,647,24).append("\x05\0\0\x06\x02",5);
        code.append(data,967);
        if (code.size()!=1028) return false;
        code.replace(54,4,offset(1026-52));
        code.replace(407,4,offset(1020-405));
        // Fighters occupy [0,count), with the last survivor at zero.
        // Protect every surviving fighter against shots in flight. If the
        // final fighter was already destroyed, let victory finish instead.
        code[468]=0;
        code[499]=15;
        code.replace(79,4,offset(1028-77));
        code.append(data,444,5).append("\x25\0",2).append(offset(411-1033)).append("\x20\0",2);
        code.replace(9,4,offset(static_cast<int>(code.size())));
        data.swap(code);
    } else return false;
    return true;
}
}

// English GOG 1.03 only. These small local dialogue conditions come from
// the installed assets. This routine never opens an original or a save for writing.
template<class DigestMatches>
bool repairQuestChecks(const std::filesystem::path& game,std::ostream& log,
                       DigestMatches matches) noexcept {
    namespace fs=std::filesystem;
    using namespace quest_detail;
    auto report=[&](const char* detail) noexcept {
        try { log<<"Dialogue checks: "<<detail<<std::endl; } catch (...) {}
    };
    try {
        const auto dir=game/"Override";
        auto lower=[](const fs::path& p) {
            auto s=p.filename().string();
            for (char& c:s) if (c>='A' && c<='Z') c=char(c-'A'+'a');
            return s;
        };
        using Installed=std::set<size_t>;
        auto inspect=[&](Installed& found) {
            for (const auto& d:{game,dir,game/"modules",game/"data"})
                if (!fs::is_directory(fs::symlink_status(d))) return false;
            size_t named=0;
            for (const auto& f:fs::directory_iterator(game)) {
                if (lower(f.path())=="override" && (++named!=1 || f.path().filename()!="Override")) return false;
                if (lower(f.path().extension())==".mod") return false;
            }
            if (named!=1) return false;
            size_t known=0;
            for (const auto& f:fs::directory_iterator(dir)) {
                if (!fs::is_regular_file(f.symlink_status())) return false;
                const auto name=f.path().filename();
                const auto old=std::find_if(std::begin(existing),std::end(existing),
                    [&](const Asset& a){return name==a.file;});
                if (old!=std::end(existing)) {
                    if (!matches(f.path(),old->hash)) return false;
                    ++known;
                    continue;
                }
                const auto it=std::find_if(std::begin(changes),std::end(changes),
                    [&](const Change& c){return name==c.file;});
                if (it==std::end(changes) || !matches(f.path(),it->result)) return false;
                found.insert(size_t(it-changes));
            }
            return known==std::size(existing);
        };
        Installed done;
        if (!inspect(done)) { report("skipped unknown or modified overrides"); return false; }
        if (done.size()==std::size(changes)) { report("verified installed conditions"); return false; }
        std::set<std::string> modules;
        for (const auto& file:fs::directory_iterator(game/"modules")) {
            if (!fs::is_regular_file(file.symlink_status()) || lower(file.path().extension())!=".rim" ||
                !modules.insert(lower(file.path().stem())).second || modules.size()>234) return false;
        }
        if (modules.size()!=234) return false;
        for (const auto& name:modules) {
            bool script=name.size()>2 && name.compare(name.size()-2,2,"_s")==0;
            if (!modules.count(script ? name.substr(0,name.size()-2) : name+"_s")) return false;
        }
        for (const auto& a:stock) {
            const auto path=game/a.file;
            if (!fs::is_regular_file(fs::symlink_status(path)) || !matches(path,a.hash)) {
                report("skipped unrecognized game files"); return false;
            }
        }
        const auto stage=game/(".k1-dialogue-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!fs::create_directory(stage)) return false;
        struct Guard {
            const fs::path& path;
            ~Guard() noexcept {
                try {
                    std::error_code ec;
                    if (!fs::is_directory(fs::symlink_status(path,ec))) return;
                    for (const auto& c:changes) fs::remove(path/c.file,ec);
                    fs::remove(path,ec);
                } catch (...) {}
            }
        } guard{stage};
        for (size_t i=0;i<std::size(changes);++i) {
            if (done.count(i)) continue;
            const auto& c=changes[i];
            std::string code(c.bytes,'\0');
            std::ifstream in(game/c.archive,std::ios::binary);
            if (!in.seekg(c.offset).read(code.data(),static_cast<std::streamsize>(c.bytes)) || !fix(i,code)) return false;
            std::ofstream out(stage/c.file,std::ios::binary);
            out.write(code.data(),static_cast<std::streamsize>(code.size()));
            out.close();
            if (!out || !matches(stage/c.file,c.result)) { report("verification failed"); return false; }
        }
        // Install corresponding journal outcomes before enabling new branches.
        for (size_t step=0;step<std::size(changes);++step) {
            const size_t i=(step+5)%std::size(changes);
            if (done.count(i)) continue;
            Installed current;
            if (!inspect(current) || current!=done) return false;
            const auto from=stage/changes[i].file,to=dir/changes[i].file;
#ifdef _WIN32
            if (::_wrename(from.c_str(),to.c_str())!=0) return false;
#else
            fs::create_hard_link(from,to);
#endif
            done.insert(i);
        }
        report("installed verified local quest corrections");
        return true;
    } catch (...) { report("skipped unavailable or changed data"); return false; }
}
}
