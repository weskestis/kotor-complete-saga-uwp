// SPDX-License-Identifier: GPL-2.0-or-later
// Link the pinned Boxedwine filesystem without the CPU, GUI or guest memory.
#include "boxedwine.h"
#include "knativethread.h"
#include <string>
#include <memory>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <unistd.h>
thread_local KThread* KThread::runningThread;
void KNativeThread::sleep(U32) {}
void KMemory::performOnMemory(U32,U32,bool,std::function<bool(U8*,U32)>) {std::abort();}
void internal_log(BString s, FILE* f) {fputs(s.c_str(), f);}
void internal_kpanic(BString s) {fputs(s.c_str(), stderr);std::abort();}
namespace fs = std::filesystem;
std::string read(const fs::path& p) {
    std::ifstream file(p,std::ios::binary);
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
int main(int argc, char** argv) {
    if (argc!=2)return 2;
    auto root=fs::absolute(argv[1]);
    if(!fs::create_directory(root))return 2;
    auto disk=root/"mnt"/"drive_k";
    fs::create_directories(disk/"saves");
    fs::create_directories(disk/"futuregame"/"sub");
    fs::create_directories(root/"dosdevices");
    std::ofstream(root/"dosdevices"/"k.link")<<"/mnt/drive_k";
    for(auto name:{"saves/self","saves/existing","saves/source","saves/new","saves/old","saves/handles","futuregame/sub/save.sav"})
        std::ofstream(disk/name)<<name;
    auto init=[&](){Fs::initFileSystem(BString::copy(root.string().c_str()));};
    auto node=[](const char* p){
        auto n=Fs::getNodeFromLocalPath(B(""),BString::copy(p),true);
        if(!n)throw std::runtime_error(std::string("missing VFS node ")+p);
        return n;
    };
    int failed=0;
    auto check=[&](bool ok, const char* name) {
        if(!ok) ++failed;
        std::cout<<(ok?"PASS ":"FAIL ")<<name<<std::endl;
    };
    init();
    {
        auto self=node("/mnt/drive_k/saves/self");
        int rc=self->rename(B("/dosdevices/k/saves/self"));
        check(rc==0 && read(disk/"saves/self")=="saves/self","same file through alias");
    }
    {
        auto old=node("/mnt/drive_k/saves/existing");
        auto source=node("/mnt/drive_k/saves/source");
        // Lose the staged file after it was cached, before the replacement.
        fs::remove(disk/"saves/source");
        int rc=source->rename(B("/dosdevices/k/saves/existing"));
        check(rc!=0 && read(disk/"saves/existing")=="saves/existing" &&
              node("/mnt/drive_k/saves/existing")==old,"failed replacement keeps destination");
    }
    {
        auto src=node("/mnt/drive_k/saves/new");
        int rc=src->rename(B("/dosdevices/k/saves/old"));
        check(rc==0 && read(disk/"saves/old")=="saves/new" && !fs::exists(disk/"saves/new"),"replace save file");
        check(src->path=="/mnt/drive_k/saves/old" && node("/mnt/drive_k/saves/old")==src,"canonical cached target");
    }
    {
        auto dir=node("/mnt/drive_k/futuregame");
        auto nested=node("/mnt/drive_k/futuregame/sub/save.sav");
        int rc=dir->rename(B("/dosdevices/k/gameinprogress"));
        check(rc==0 && nested->path=="/mnt/drive_k/gameinprogress/sub/save.sav" &&
              read(nested->nativePath.c_str())=="futuregame/sub/save.sav","nested save staging");
    }
    {
        auto src=node("/mnt/drive_k/saves/handles");
        std::unique_ptr<FsOpenNode> handle(src->open(K_O_RDONLY));
        if(!handle) return 3;
        handle->seek(3);
        int rc=src->rename(B("/mnt/drive_k/missing/slot"));
        check(rc!=0 && handle->isOpen() && handle->getFilePointer()==3,"open handle after missing parent");
        rc=src->rename(B("/mnt/drive_k/gameinprogress"));
        check(rc!=0 && handle->isOpen() && handle->getFilePointer()==3,"open handle after file/dir conflict");
    }
    {
        auto src=node("/mnt/drive_k/saves/handles");
        std::unique_ptr<FsOpenNode> handle(src->open(K_O_RDONLY));
        if(!handle) return 3;
        handle->seek(4);
        auto old=src->nativePath;
        // Under root the permission bit alone cannot force a failed unlink.
        fs::permissions(disk/"saves",fs::perms::owner_read|fs::perms::owner_exec);
        if(access((disk/"saves").c_str(),W_OK)!=0) {
            bool deleted=src->remove();
            check(!deleted && src->nativePath==old && handle->isOpen() && handle->getFilePointer()==4 &&
                 node("/mnt/drive_k/saves/handles")==src,"failed delete preserves path, cache and open handle");
        } else std::cout<<"SKIP directory permissions cannot block unlink on this host\n";
        fs::permissions(disk/"saves",fs::perms::owner_all);
    }
    Fs::shutDown();
    init();
    check(read(node("/dosdevices/k/gameinprogress/sub/save.sav")->nativePath.c_str())=="futuregame/sub/save.sav","restore nested save after restart");
    check(read(node("/dosdevices/k/saves/old")->nativePath.c_str())=="saves/new","load replaced save after restart");
    Fs::shutDown();
    // Refresh the VFS between writes so each iteration discovers the old slot
    // on disk. Verify the payload and DOS sidecar track the new save.
    bool restored=true;
    for(int i=0;i<100 && restored;++i) {
        auto payload=std::string("quicksave ")+std::to_string(i);
        std::ofstream(disk/"saves"/"slot.tmp")<<payload;
        std::ofstream(disk/"saves"/"slot.tmp.user.DOSATTRIB")<<i;
        init();
        auto src=node("/dosdevices/k/saves/slot.tmp");
        restored=src->rename(B("/dosdevices/k/saves/old"))==0;
        Fs::shutDown();
        init();
        restored=restored && !fs::exists(disk/"saves"/"slot.tmp") &&
                 read(node("/dosdevices/k/saves/old")->nativePath.c_str())==payload &&
                 read(disk/"saves"/"old.user.DOSATTRIB")==std::to_string(i);
        Fs::shutDown();
    }
    check(restored,"100 save replacements with fresh filesystem and DOS attributes");
    // Use small synthetic GFF and MOD tables. The host must capture the
    // previous complete generation before any of these files disappear.
    const auto backups=root.parent_path()/"K1-SaveBackups";
    const auto wanted=root/"expected";
    fs::create_directory(wanted);
    auto write=[](const fs::path& p,const std::string& bytes) {
        std::ofstream(p,std::ios::binary)<<bytes;
    };
    auto gff=[](const std::string& tag) {
        std::string bytes=tag+"V3.2";
        bytes.resize(68);
        bytes[8]=56; bytes[12]=1;
        for(int i=16;i<=48;i+=8)bytes[i]=68;
        return bytes;
    };
    auto fixture=[&](const std::string& name,bool automatic) {
        const auto slot=disk/"saves"/name;
        fs::create_directory(slot);
        write(slot/"savenfo.res",gff("NFO "));
        write(slot/"GLOBALVARS.res",gff("GVT "));
        write(slot/"PARTYTABLE.res",gff("PT  "));
        std::string payload="MOD V1.0";
        payload.resize(193);
        payload[16]=1; payload[24]=char(160); payload[28]=char(184);
        payload[184]=char(192); payload[188]=1; payload[192]='A';
        write(slot/"SAVEGAME.sav",payload);
        if(automatic)write(slot/"pifo.ifo",gff("IFO "));
        else {
            std::string image(18+256*256*3,0);
            image[2]=2; image[13]=image[15]=1; image[16]=24;
            write(slot/"Screen.tga",image);
        }
        return slot;
    };
    const auto quick=fixture("000000 - QUICKSAVE",false);
    const auto automatic=fixture("000001 - AUTOSAVE",true);
    fixture("000002 - MANUAL",false);
    fs::copy(automatic,wanted/automatic.filename(),fs::copy_options::recursive);
    init();
    auto removeQuick=[&](){return node("/mnt/drive_k/saves/000000 - QUICKSAVE/Screen.tga")->remove();};
    check(node("/mnt/drive_k/saves/000002 - MANUAL/Screen.tga")->remove() &&
          !fs::exists(backups),"manual save stays outside backup scope");
    check(removeQuick() && fs::is_regular_file(backups/"QUICKSAVE.zip"),"quicksave captured before deletion");
    {
        std::unique_ptr<FsOpenNode> out(node("/mnt/drive_k/saves/000001 - AUTOSAVE/savenfo.res")
                                      ->open(K_O_WRONLY|K_O_TRUNC));
        check(out && fs::file_size(automatic/"savenfo.res")==0 && fs::is_regular_file(backups/"AUTOSAVE.zip"),
              "autosave captured before truncation");
    }
    const auto first=read(backups/"QUICKSAVE.zip");
    Fs::shutDown();
    fixture("000000 - QUICKSAVE",false);
    auto bytes=read(quick/"SAVEGAME.sav");
    bytes.back()='B';
    write(quick/"SAVEGAME.sav",bytes);
    fs::copy(quick,wanted/quick.filename(),fs::copy_options::recursive);
    init();
    check(removeQuick() && read(backups/"QUICKSAVE.zip")!=first,"new complete quicksave replaces backup");
    Fs::shutDown();
    const auto good=read(backups/"QUICKSAVE.zip");
    for(const auto* file:{"SAVEGAME.sav","PARTYTABLE.res","GLOBALVARS.res","savenfo.res","Screen.tga"}) {
        fixture("000000 - QUICKSAVE",false);
        fs::resize_file(quick/file,fs::file_size(quick/file)-1);
        init();
        if(!removeQuick() || read(backups/"QUICKSAVE.zip")!=good)return 1;
        Fs::shutDown();
    }
    check(true,"each truncated slot component leaves previous backup intact");
    return failed?1:0;
}
