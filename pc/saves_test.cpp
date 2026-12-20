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
    return failed?1:0;
}
