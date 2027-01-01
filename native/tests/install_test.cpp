// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic ZIP and split 7z fixtures exercise streaming import on Windows and Linux.
#include "install.hpp"
#include "install_modules.hpp"
#include <cstdint>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <zlib.h>
namespace {
namespace fs=std::filesystem;
void require(bool p,const char* desc){if(!p)throw std::runtime_error(desc);}
void word(std::string& s,std::uint64_t v,int width=2){
    while(width-->0){s.push_back(static_cast<char>(v&255));v>>=8;}
}
std::uint32_t checksum(const std::string& s){
    return static_cast<std::uint32_t>(crc32(0,reinterpret_cast<const Bytef*>(s.data()),static_cast<uInt>(s.size())));
}
void save(const fs::path& path,const std::string& data){
    std::ofstream f(path,std::ios::binary);
    f.write(data.data(),static_cast<std::streamsize>(data.size()));
    f.close();
    require(bool(f),"Writing import fixture");
}
const auto resources=[]{
    std::vector<std::string> files={"dialog.tlk","chitin.key","data/models.bif","data/scripts.bif",
        "data/2da.bif","data/templates.bif","data/layouts.bif",
        "TexturePacks/swpc_tex_gui.erf","TexturePacks/swpc_tex_tpa.erf",
        "data/sounds.bif","streammusic/al_en_rmmtarlrg.wav","streammusic/57.wav","movies/hspace.bik",
        "movies/01a.bik"};
    for(const char* code:k1::bundle::campaign_modules){
        files.push_back(std::string("modules/")+code+".rim");
        files.push_back(std::string("modules/")+code+"_s.rim");
    }
    return files;
}();
struct Zip {
    std::string zip,directory;
    unsigned count=0;
    void add(const std::string& name,const std::string& data,bool store=true,bool corrupt=false){
        auto at=zip.size();
        std::string h;
        word(h,20);word(h,0);word(h,store?0:8);word(h,0,4);
        word(h,corrupt?0:checksum(data),4);
        word(h,store?data.size():3,4);word(h,data.size(),4);word(h,name.size());word(h,0);
        word(zip,0x04034b50,4);zip+=h;zip+=name;
        if(store)zip+=data;
        else {require(data=="A","ZIP deflate fixture");zip.append("\x73\x04\0",3);}
        word(directory,0x02014b50,4);word(directory,20);directory+=h;
        directory.append(10,'\0');word(directory,at,4);directory+=name;
        ++count;
    }
    std::string finish(){
        auto at=zip.size();
        zip+=directory;
        word(zip,0x06054b50,4);word(zip,0,4);
        word(zip,count);word(zip,count);
        word(zip,directory.size(),4);word(zip,at,4);word(zip,0);
        return zip;
    }
};
void archive(const fs::path& path,const std::string& extra,bool corrupt=false,const std::string& omit={}){
    auto files=resources;
    files.insert(files.end(),{"swkotor.exe","saves/test.rim","miles/sound.dll",extra});
    Zip out;
    bool store=false;
    for(const auto& item:files){
        if(item==omit)continue;
        out.add("game/"+item,"A",store,corrupt&&item==extra);
        store=!store;
    }
    save(path,out.finish());
}

void partial_copy(const fs::path& temp){
    const auto state=temp/"Partial",primary=state/"KOTOR1_PC",backup=state/"KOTOR1_PC_Recovery";
    const auto zip=state/"KOTOR1_PC.zip",slot=state/"Saves"/"Slot1.k1save";
    fs::create_directories(primary);
    fs::create_directories(slot.parent_path());
    save(slot,"save");
    save(primary/"chitin.key","different");
    save(primary/"notes.txt","original");
    auto read=[](const fs::path& file){
        std::ifstream in(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>{in},{});
    };
    auto fails=[&]{
        try{(void)k1::install_game(state);}
        catch(const std::runtime_error&){return;}
        throw std::runtime_error("Invalid or incomplete recovery accepted");
    };
    require(k1::install_game(state).empty(),"A lone KEY is not an installation");
    archive(zip,"movies/extra.bik",false,"modules/korr_m38ab_s.rim");
    fails();
    require(!fs::exists(backup),"Missing area accepted before extraction");
    archive(zip,"data/../bad.bif");
    fails();
    require(!fs::exists(backup) && !fs::exists(primary/".k1-importing"),"Invalid ZIP changed partial copy");
    archive(zip,"movies/extra.bik",true);
    fails();
    require(fs::exists(backup/".k1-importing") && !fs::exists(primary/"dialog.tlk"),
            "Recovery wrote to the manual copy");
    fs::remove(zip);
    fails(); // Even with the core resources present, the interrupted import needs its source.
    save(primary/"dialog.tlk","partial");
    require(!fs::exists(primary/".k1-importing"),"Unexpected manual marker");
    archive(zip,"movies/extra.bik");
    require(k1::install_game(state)==backup && read(backup/"movies/extra.bik")=="A" &&
            !fs::exists(backup/".k1-importing"),"Interrupted recovery did not resume");
    fs::remove(zip);
    require(k1::install_game(state)==backup && read(primary/"chitin.key")=="different" &&
            read(primary/"dialog.tlk")=="partial" && read(primary/"notes.txt")=="original" &&
            read(slot)=="save" && !fs::exists(primary/"data"),"Recovery did not preserve existing files");
    // A subsequently completed manual install wins, regardless of stale archives.
    fs::copy(backup/"data",primary/"data",fs::copy_options::recursive);
    fs::copy(backup/"modules",primary/"modules",fs::copy_options::recursive);
    save(zip,"unusable");
    require(k1::install_game(state)==primary,"Manual copy did not take priority");
    const auto area=primary/"modules"/"tar_m10ab.rim";
    const auto objects=primary/"modules"/"tar_m10ab_s.rim";
    fs::rename(area,primary/"tar_m10ab.rim");
    require(k1::install_game(state)==backup,"Mixed RIM pair masked recovery");
    fs::rename(objects,primary/"tar_m10ab_s.rim");
    require(k1::install_game(state)==primary,"Flat pair fallback failed");
    fs::resize_file(primary/"tar_m10ab.rim",0);
    require(k1::install_game(state)==backup,"Empty midgame RIM masked recovery");
    save(primary/"tar_m10ab.rim","A");
    fs::resize_file(primary/"data"/"models.bif",0);
    require(k1::install_game(state)==backup,"Empty BIF masked installed game");
    fs::remove(backup/"modules"/"end_m01aa.rim");
    archive(zip,"movies/extra.bik");
    fails();
    require(!fs::exists(backup/".k1-importing") && !fs::exists(primary/".k1-importing") &&
            read(slot)=="save","Two incomplete copies must not be merged");
    // Resume may reuse verified files only. A conflicting resource or a
    // temporary file with an incomplete marker must remain untouched.
    save(primary/".k1-importing","K1P");
    save(primary/".k1-unpacking","unknown");
    fails();
    require(read(primary/".k1-unpacking")=="unknown","Partial marker authorized cleanup");
    fs::remove(primary/".k1-unpacking");
    save(primary/".k1-importing","K1PACK01\n");
    fails();
    require(read(primary/"dialog.tlk")=="partial" && read(primary/"chitin.key")=="different" &&
            read(slot)=="save","Interrupted import replaced conflicting resources");
}

// One Copy stream and one file. Use the three-byte 7z size encoding for
// this small MSIX. The importer only links the inflate and checksum routines.
std::string envelope(const std::string& msix){
    require(msix.size()>=16384&&msix.size()<(1u<<21),"7z fixture size");
    std::string size;
    word(size,0xc0|(msix.size()>>16),1);word(size,msix.size(),2);
    std::string header("\x01\x04\x06\0\x01\x09",6); // MainStreamsInfo, PackInfo
    header+=size;
    header.append("\0\x07\x0b\x01\0\x01\x01\0\x0c",9); // Folder, Copy, unpack size
    header+=size;
    header.append("\0\x08\0\0\x05\x01\x11",7); // SubStreamsInfo, FilesInfo, Name
    const std::string name="fixture.msix";
    word(header,1+2*(name.size()+1),1);word(header,0,1);
    for(char c:name)word(header,c);
    word(header,0,4); // UTF-16 terminator, end FilesInfo and end Header
    std::string next;
    word(next,msix.size(),8);word(next,header.size(),8);word(next,checksum(header),4);
    std::string result("7z\xbc\xaf\x27\x1c\0\x04",8);
    word(result,checksum(next),4);
    return result+next+msix+header;
}
std::string bytes(const std::string& name){
    if(name!="dialog.tlk")return name+'\0';
    std::string data;
    for(unsigned i=0;i<16100;++i)data.push_back(static_cast<char>((31*i)&255));
    return data;
}
constexpr std::size_t seam=12288;
enum class Damage { none,index,payload };
std::string delivery(Damage damage=Damage::none){
    auto files=resources;
    files.insert(files.end(),{"swkotor.exe","miles/sound.dll"});
    std::string index,stream;
    word(index,files.size(),4);
    for(const auto& name:files){
        const auto data=bytes(name);
        word(index,data.size(),8);word(index,data.size()+5,8);word(index,checksum(data),4);
        word(index,name.size());index+=name;
        // One final uncompressed block in each raw DEFLATE stream.
        word(stream,1,1);word(stream,data.size());word(stream,0xffff^data.size());
        stream+=data;
    }
    const auto crc=checksum(index);
    if(damage==Damage::index)index.back()^=1;
    if(damage==Damage::payload)stream.at(1500)^=1;

    // With 12 KiB parts, split a local ZIP header, a DEFLATE block,
    // the second K1PACK header and a central directory entry respectively.
    Zip msix;
    auto pad=[&](const std::string& name,std::size_t end){
        const auto start=32+msix.zip.size()+30+name.size();
        require(start<end,"MSIX fixture padding");
        msix.add(name,std::string(end-start,'x'));
    };
    pad("ignored.exe",seam-10);
    const std::string first="data/KOTOR1_01.k1pack",second="data/KOTOR1_02.k1pack";
    const auto payload=32+msix.zip.size()+30+first.size()+28+index.size();
    const auto split=3*seam-6-30-second.size()-payload;
    require(payload<2*seam && payload>2*seam-2048 && split>2*seam-payload && split<16100,"Pack seam locations");
    auto pack=[&](unsigned number,const std::string& part){
        std::string volume="K1PACK01";
        word(volume,number);word(volume,2);
        word(volume,index.size(),4);word(volume,crc,4);word(volume,part.size(),8);
        if(number==1)volume+=index;
        return volume+part;
    };
    msix.add(first,pack(1,stream.substr(0,split)));
    msix.add(second,pack(2,stream.substr(split)));
    pad("ignored.dll",4*seam-17);
    return envelope(msix.finish());
}
void split_import(const fs::path& temp){
    const auto state=temp/"Legacy",dest=state/"KOTOR1_PC";
    fs::create_directory(state);
    const auto part=[&](unsigned i){return state/("KOTOR1-0.2.1.0.7z.00"+std::to_string(i));};
    auto write=[&](const std::string& data,std::size_t width=seam){
        require(data.size()>4*width&&data.size()<=5*width,"Five fixture parts");
        for(unsigned i=1;i<=5;++i)save(part(i),data.substr((i-1)*width,width));
    };
    auto reject=[&](const std::string& expected){
        try{(void)k1::install_game(state);}
        catch(const std::runtime_error& e){
            require(std::string(e.what()).find(expected)!=std::string::npos,"Unexpected archive rejection");
            return;
        }
        throw std::runtime_error("Damaged split archive accepted");
    };
    const auto good=delivery();
    write(good);fs::remove(part(3));reject("Missing KOTOR1-0.2.1.0.7z.003");
    write(good);fs::resize_file(part(2),seam-1);reject("Expected the original five");
    auto corrupt=good;
    corrupt.at(8)^=1;write(corrupt);reject("Expected the original five"); // Start header CRC
    corrupt=good;
    corrupt.back()^=1;write(corrupt);reject("Expected the original five"); // Next header CRC
    write(delivery(Damage::index));reject("Damaged index");
    require(!fs::exists(dest),"Invalid split metadata created output");
    write(delivery(Damage::payload));reject("Damaged game pack at dialog.tlk");
    require(fs::is_regular_file(dest/".k1-importing")&&!fs::exists(dest/"dialog.tlk"),"Bad resource published");
    auto verify=[&]{
        int last=-1;
        const auto result=k1::install_game(state,[&](int p,const std::string&){
            require(p>=last&&p<=100,"Split installation progress");last=p;
        });
        require(result==dest&&last==100&&!fs::exists(dest/".k1-importing")&&
                !fs::exists(dest/".k1-unpacking"),"Split install completion");
        require(!fs::exists(dest/"swkotor.exe")&&!fs::exists(dest/"miles")&&
                !fs::exists(dest/"ignored.exe")&&!fs::exists(dest/"ignored.dll"),"Imported program files");
        for(const auto& name:resources){
            std::ifstream in(dest/name,std::ios::binary);
            const std::string actual(std::istreambuf_iterator<char>{in},{});
            require(actual==bytes(name),"Split resource bytes");
        }
    };
    write(good);verify(); // Recover the interrupted import.
    fs::remove_all(dest);
    write(good,11000);verify(); // A different boundary crosses the index.
}
}
void test_install(const std::filesystem::path& temp){
    split_import(temp);
    partial_copy(temp);
    auto state=temp/"LocalState";fs::create_directory(state);
    auto zip=state/"KOTOR1_PC.zip";
    auto dest=state/"KOTOR1_PC";
    auto fails=[&]{
        bool failed=false;
        try{k1::install_game(state);}catch(const std::runtime_error&){failed=true;}
        require(failed,"Bad install accepted");
    };
    archive(zip,"data/../../bad.bif");fails();
    require(!fs::exists(state/"bad.bif")&&!fs::exists(dest),"ZIP path validation");
    archive(zip,"Data/MODELS.bif");fails();
    require(!fs::exists(dest),"Case-insensitive duplicate");
    archive(zip,"dialog.tlk");fails();
    archive(zip,"movies/extra.bik",true);fails();
    require(fs::is_regular_file(dest/".k1-importing")&&!fs::exists(dest/"movies/extra.bik"),"Import interruption");
    archive(zip,"movies/extra.bik");
    int last=-1;
    auto path=k1::install_game(state,[&](int p,const std::string&){
        require(p>=last&&p<=100,"Installation progress");last=p;
    });
    require(path==dest&&last==100&&!fs::exists(dest/".k1-importing"),"Resume ZIP");
    require(!fs::exists(dest/"swkotor.exe")&&!fs::exists(dest/"saves")&&!fs::exists(dest/"miles"),"ZIP import scope");
    for(auto entry:{"movies/extra.bik","dialog.tlk","chitin.key","data/models.bif"})
        require(fs::file_size(dest/entry)==1&&std::ifstream(dest/entry,std::ios::binary).get()=='A',"ZIP member bytes");
    fs::remove(zip);
    require(k1::install_game(state)==dest,"Installed data must work without the archive");
}
