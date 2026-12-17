// SPDX-License-Identifier: GPL-3.0-or-later
#include "UsbFiles.hpp"
#include "../../src/RoomZip.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Search.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <utility>

namespace kotor::xbox {
namespace {
namespace fs=std::filesystem;
using namespace winrt::Windows::Storage;
using namespace winrt::Windows::Storage::Streams;
using winrt::hresult_error;
using winrt::Windows::Foundation::AsyncStatus;

template<class Operation>
auto complete(const Operation& op) {
    if(op.wait_for(std::chrono::seconds(20))==AsyncStatus::Started) {
        op.Cancel();
        throw std::runtime_error("Storage timed out. Press A to rescan.");
    }
    return op.GetResults();
}

// Translate std::istream reads into bounded WinRT requests. The existing
// resource decoders can continue seeking around multi-gigabyte BIFs and
// ERFs without a local cache or a drive letter.
class UsbBuffer final:public std::streambuf {
    IRandomAccessStreamWithContentType stream_;
    std::int64_t size_{},position_{};
    std::size_t fetch(char* dest,std::size_t wanted) {
        const auto count=static_cast<std::uint32_t>((std::min<std::size_t>)(
            {wanted,1024u*1024u,static_cast<std::size_t>(size_-position_)}));
        if(!count)return 0;
        try {
            stream_.Seek(static_cast<std::uint64_t>(position_));
            auto data=complete(stream_.ReadAsync(Buffer(count),count,InputStreamOptions::None));
            auto bytes=data.Length();
            if(!bytes || bytes>count)throw std::runtime_error("Short storage read");
            std::memcpy(dest,data.data(),bytes);
            return bytes;
        } catch(const hresult_error&) {
            throw std::runtime_error("Storage read failed. Press A to rescan.");
        }
    }
protected:
    pos_type seekoff(off_type off,std::ios_base::seekdir dir,std::ios_base::openmode mode) override {
        if(!(mode&std::ios_base::in) || (mode&std::ios_base::out))return pos_type(-1);
        const auto base=dir==std::ios_base::beg?0:dir==std::ios_base::end?size_:position_;
        if(off < -base || off > size_-base)return pos_type(-1);
        position_=base+off;
        return pos_type(position_);
    }
    pos_type seekpos(pos_type pos,std::ios_base::openmode mode) override {
        return seekoff(static_cast<off_type>(pos),std::ios_base::beg,mode);
    }
    std::streamsize xsgetn(char* dest,std::streamsize n) override {
        std::streamsize copied=0;
        while(copied<n && position_<size_) {
            auto bytes=static_cast<std::streamsize>(fetch(dest+copied,static_cast<std::size_t>(n-copied)));
            if(!bytes)break;
            copied+=bytes;
            position_+=bytes;
        }
        return copied;
    }
    int_type underflow() override {
        char c{};
        return fetch(&c,1)?traits_type::to_int_type(c):traits_type::eof();
    }
    int_type uflow() override {
        auto value=underflow();
        if(value!=traits_type::eof())++position_;
        return value;
    }
public:
    explicit UsbBuffer(const StorageFile& file):stream_(complete(file.OpenReadAsync())) {
        const auto bytes=stream_.Size();
        if(bytes>static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)()))
            throw std::runtime_error("Storage file too large.");
        size_=static_cast<std::int64_t>(bytes);
    }
};
class UsbStream final:public std::istream {
    UsbBuffer buffer_;
public:
    explicit UsbStream(const StorageFile& file):std::istream(nullptr),buffer_(file) {rdbuf(&buffer_);}
};

StorageFolder child(const StorageFolder& parent,const wchar_t* name) {
    auto item=complete(parent.TryGetItemAsync(name));
    return item?item.try_as<StorageFolder>():StorageFolder{nullptr};
}

// The native directory listing can miss a Device Portal upload. Ask the
// storage broker for the exact file before attempting a second enumeration.
// The ZIP reader keeps the StorageFile, not a path rebuilt from its name.
saga::GameFiles internalPacks(const StorageFolder& state) {
    auto game=child(state,L"KOTOR1");
    saga::GameFiles packs;
    packs.roomHint="ZIP found. No complete rooms inside. Check the pack.";
    auto add=[&](const StorageFile& file, const fs::path& label) {
        if(packs.files.size()>=32)return;
        packs.files.push_back({label,[file]()->std::unique_ptr<std::istream>{
            try {return std::make_unique<UsbStream>(file);}
            catch(const hresult_error&) {
                throw std::runtime_error("Cannot open internal ZIP. Finish the upload and press LB.");
            }
        }});
    };
    std::string problem;
    auto exact=[&](const StorageFolder& folder,bool& seen) {
        auto item=complete(folder.TryGetItemAsync(L"KOTOR1_Prologue.zip"));
        if(!item)return false;
        auto file=item.try_as<StorageFile>();
        if(!file)return false;
        seen=true;
        add(file,"KOTOR1_Prologue.zip");
        try {
            saga::appendRoomZips(packs,1);
            return true;
        } catch(const std::runtime_error& error) {
            // A partial original must not hide a completed renamed copy.
            if(problem.empty())problem=error.what();
            packs.files.clear();
            return false;
        }
    };
    bool gameSeen=false,stateSeen=false;
    if((game && exact(game,gameSeen)) || exact(state,stateSeen))return packs;

    auto renamed=[&](const StorageFolder& folder,bool top) {
        for(std::uint32_t at=0;at<32768 && packs.files.size()<32;) {
            auto page=complete(folder.GetFilesAsync(Search::CommonFileQuery::DefaultQuery,at,128));
            if(!page.Size())break;
            at+=page.Size();
            for(auto const& file:page) {
                fs::path name(file.Name().c_str());
                if(name.has_parent_path())continue;
                auto text=name.u8string();
                for(auto& c:text)if(c>='A' && c<='Z')c=char(c-'A'+'a');
                if((top?stateSeen:gameSeen) && text=="kotor1_prologue.zip")continue;
                if((top && text.rfind("kotor1_",0)!=0) || text.rfind("kotor2",0)==0)continue;
                if(text.size()>=8 && text.compare(text.size()-8,8,".zip.bin")==0)name=name.stem();
                else if(text.size()<4 || text.compare(text.size()-4,4,".zip")!=0)continue;
                add(file,name);
            }
        }
    };
    if(game)renamed(game,false);
    renamed(state,true);
    if(!packs.files.empty())saga::appendRoomZips(packs,1);
    else if(!problem.empty())throw std::runtime_error(problem);
    return packs;
}

saga::GameFiles catalog(const StorageFolder& folder) {
    saga::GameFiles result;
    std::uint32_t visited=0;
    auto scan=[&](const StorageFolder& dir,const fs::path& relative) {
        for(std::uint32_t at=0;;) {
            auto page=complete(dir.GetFilesAsync(Search::CommonFileQuery::DefaultQuery,at,128));
            if(!page.Size())break;
            at+=page.Size();
            visited+=page.Size();
            if(visited>32768)throw std::runtime_error("Too many files in USB game folder.");
            for(auto const& file:page) {
                const fs::path name(file.Name().c_str());
                if(name.has_parent_path() || !saga::supportedFile(name))continue;
                result.files.push_back({relative/name,[file]()->std::unique_ptr<std::istream>{
                    try {return std::make_unique<UsbStream>(file);}
                    catch(const hresult_error&) {
                        throw std::runtime_error("USB file unavailable. Reconnect and press A.");
                    }
                }});
            }
        }
    };
    scan(folder,{});
    for(auto sub:{L"Rooms",L"Override",L"TexturePacks",L"data"}) {
        auto dir=child(folder,sub);
        if(dir)scan(dir,sub);
    }
    return result;
}
saga::GameFiles selectDrive(const std::vector<StorageFolder>& drives,unsigned game) {
    if(game!=1 && game!=2)throw std::invalid_argument("Unknown USB game");
    if(drives.empty())throw std::runtime_error("No USB drive. Connect one and press A or choose Internal in Menu.");
    bool failed=false;
    for(const auto& drive:drives) {
        try {
            auto folder=child(drive,game==1?L"KOTOR1":L"KOTOR2");
            if(!folder)continue;
            auto files=catalog(folder);
            if(!files.files.empty())return files;
        } catch(const hresult_error&) {failed=true;}
    }
    if(failed)throw std::runtime_error("Cannot read USB. Check drive access or select Internal in Menu.");
    throw std::runtime_error("Put PC files in KOTOR"+std::to_string(game)+" at the USB root. Press A to retry.");
}
}
UsbApartment::UsbApartment() {
    try {winrt::init_apartment(winrt::apartment_type::multi_threaded);}
    catch(const hresult_error&) {throw std::runtime_error("Could not initialize storage reader.");}
}
UsbApartment::~UsbApartment() {winrt::uninit_apartment();}
saga::GameFiles internalPrologueFiles() {
    try {return internalPacks(ApplicationData::Current().LocalFolder());}
    catch(const hresult_error&) {
        throw std::runtime_error("Cannot read LocalState/KOTOR1. Check the upload and press LB.");
    }
}
saga::GameFiles usbGameFiles(unsigned game) {
    try {
        std::vector<StorageFolder> drives;
        auto folders=complete(KnownFolders::RemovableDevices().GetFoldersAsync());
        for(auto const& folder:folders)drives.push_back(folder);
        return selectDrive(drives,game);
    } catch(const hresult_error&) {
        throw std::runtime_error("USB unavailable. Check drive access or select Internal in Menu.");
    }
}
#ifdef SAGA_USB_SMOKE
saga::GameFiles internalPrologueFixture(const fs::path& localState) {
    try {return internalPacks(complete(StorageFolder::GetFolderFromPathAsync(localState.wstring())));}
    catch(const hresult_error&) {throw std::runtime_error("Cannot open internal test folder.");}
}
saga::GameFiles usbFixture(const std::vector<fs::path>& paths,unsigned game) {
    try {
        std::vector<StorageFolder> drives;
        for(auto const& path:paths)drives.push_back(complete(StorageFolder::GetFolderFromPathAsync(path.wstring())));
        return selectDrive(drives,game);
    } catch(const hresult_error&) {throw std::runtime_error("Cannot open test drive.");}
}
#endif
}
