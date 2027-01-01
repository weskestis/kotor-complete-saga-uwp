// SPDX-License-Identifier: GPL-2.0-or-later
// Adapted for native data-only import from pc/k1_import.hpp at 59525d396315.
#include "install.hpp"
#include "install_modules.hpp"
#include <fstream>
#include <stdexcept>
#include <sstream>
#include <vector>
#include <algorithm>
#include <utility>
#include <cstdint>
#include <array>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <ostream>
#include <set>
#include <zlib.h>

// Read private installed game data, a plain ZIP or a make_bundle.py stream.
// A volume is a fixed 28-byte LE header, the index (first volume only), then
// a slice of a single stream. Each indexed file has its own raw DEFLATE stream.
// No archives are loaded wholesale, executable code is not launched here.
namespace k1 {
namespace fs=std::filesystem;
namespace {
bool plain(const fs::path& p) {return fs::is_regular_file(fs::symlink_status(p));}
bool isFolder(const fs::path& p) {return fs::is_directory(fs::symlink_status(p));}
}
namespace bundle {
using U64 = std::uint64_t;
using U32 = std::uint32_t;
using Byte = unsigned char;
constexpr U64 MiB = 1024 * 1024, maxData = 8192 * MiB, maxStored = maxData + 256 * MiB;
constexpr size_t block = 128 * 1024, headSize = 28;

inline void require(bool good, const std::string& message) {
    if (!good) throw std::runtime_error(message);
}
inline std::string partName(unsigned i, bool single) {
    if (single) return "KOTOR1.k1pack";
    return std::string("KOTOR1_") + (i < 10 ? "0" : "") + std::to_string(i) + ".k1pack";
}
inline bool existsHere(const fs::path& p) {
    std::error_code ec;
    auto result = fs::symlink_status(p, ec);
    if (ec == std::errc::no_such_file_or_directory) return false;
    require(!ec, "Cannot inspect " + p.filename().string());
    return result.type() != fs::file_type::not_found;
}
inline void makeFolder(const fs::path& p) {
    if (!existsHere(p)) fs::create_directory(p);
    require(isFolder(p), "Expected a local directory: " + p.filename().string());
}
inline U32 update(U32 crc, const Byte* bytes, size_t length) {
    return static_cast<U32>(crc32(crc, bytes, static_cast<uInt>(length)));
}
inline std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
inline void safeName(const std::string& name) {
    static const std::set<std::string> files = {
        "swkotor.exe", "dialog.tlk", "chitin.key", "Mss32.dll", "binkw32.dll", "patch.erf"
    };
    static const std::set<std::string> folders = {
        "data", "modules", "rims", "lips", "movies", "streammusic", "streamsounds",
        "streamwaves", "TexturePacks", "miles", "Override"
    };
    const char* bad = "Invalid game path in KOTOR1 pack.";
    require(!name.empty() && name.size() <= 196, bad);
    for (unsigned char c : name)
        require(c >= 32 && c <= 126 && !std::char_traits<char>::find("<>:\"\\|?*~", 9, char(c)), bad);
    auto slash = name.find('/');
    if (slash == std::string::npos) {
        require(files.count(name) != 0, bad);
        return;
    }
    require(folders.count(name.substr(0,slash)) != 0, bad);
    unsigned depth = 1;
    while (slash != std::string::npos) {
        auto start = slash + 1;
        slash = name.find('/',start);
        auto word = lower(name.substr(start,slash-start));
        require(++depth <= 12 && !word.empty() && word.back() != '.' && word.back() != ' ', bad);
        auto stem = word.substr(0,word.find('.'));
        while (!stem.empty() && stem.back() == ' ') stem.pop_back();
        require(stem != "con" && stem != "prn" && stem != "aux" && stem != "nul"
                && stem != "conin$" && stem != "conout$", bad);
        require(!(stem.size() == 4 && stem[3] >= '0' && stem[3] <= '9' &&
                  (stem.compare(0,3,"com") == 0 || stem.compare(0,3,"lpt") == 0)), bad);
    }
}
struct Cursor {
    const Byte* next;
    size_t left;
    U64 read(unsigned n) {
        require(n <= sizeof(U64) && left >= n, "Truncated game index.");
        U64 value = 0;
        for (unsigned i = 0; i < n; ++i) value |= U64(*next++) << (8 * i);
        left -= n;
        return value;
    }
    void skip(size_t n) {
        require(n <= left, "Truncated game index.");
        next += n;
        left -= n;
    }
    std::string text(size_t n) {
        require(n <= left, "Truncated game path.");
        std::string result(reinterpret_cast<const char*>(next),n);
        next += n;
        left -= n;
        return result;
    }
};
struct Item {
    U64 length, compressed;
    U32 crc;
    std::string name;
    bool stored=false;
};
bool resource(const std::string& ext) {
    static const std::set<std::string> allowed={".tlk",".key",".bif",".rim",".mod",".erf",".wav",".bik",".tpc",".tga",".txi",".mdx",".mdl",".wok",".dlg",".2da",".ncs"};
    return allowed.count(ext)!=0;
}
struct ZipEntry {
    Item item;
    U64 start;
};
struct Volume {
    fs::path path;
    U64 start, size;
};
// Only physical byte ranges are exposed to the importer. In the five-part
// delivery the MSIX is stored verbatim, and a K1PACK may span two parts.
struct Ranges {
    std::vector<Volume> spans;
    U64 length=0;

    void add(const fs::path& p,U64 start,U64 count) {
        require(length<=maxStored && count<=maxStored-length,"Game archive too large.");
        spans.push_back({p,start,count});
        length+=count;
    }
    static Ranges file(const fs::path& p) {
        Ranges result;
        result.add(p,0,fs::file_size(p));
        return result;
    }
    Ranges slice(U64 offset,U64 count) const {
        require(offset<=length && count<=length-offset,"Incomplete game volume.");
        Ranges result;
        for(const auto& span:spans) {
            if(!count)break;
            if(offset>=span.size){offset-=span.size;continue;}
            auto n=(std::min)(span.size-offset,count);
            result.add(span.path,span.start+offset,n);
            count-=n;
            offset=0;
        }
        return result;
    }
};
class Metadata {
    const Ranges& file;
    fs::path opened;
    std::ifstream in;
public:
    explicit Metadata(const Ranges& src):file(src){}
    std::vector<Byte> read(U64 pos,size_t count) {
        require(count<=16*MiB,"Invalid archive directory size.");
        std::vector<Byte> data(count);
        size_t at=0;
        const auto bytes=file.slice(pos,count);
        for(const auto& span:bytes.spans) {
            if(span.path!=opened) {
                opened=span.path;
                in=std::ifstream(opened,std::ios::binary);
            }
            in.seekg(static_cast<std::streamoff>(span.start));
            require(bool(in.read(reinterpret_cast<char*>(data.data()+at),static_cast<std::streamsize>(span.size))),
                    "Cannot read "+span.path.filename().string());
            at+=static_cast<size_t>(span.size);
        }
        return data;
    }
};
// Support only the stored legacy delivery, not general 7z decoding. Never
// use file names from the outer container. Validate both header CRCs, then
// bound the nested ZIP using its directory and end record. The K1PACK index
// and each uncompressed game resource are verified by the ordinary reader.
Ranges legacyParts(const std::map<unsigned,fs::path>& parts) {
    Ranges outer;
    const char* error="Expected the original five KOTOR1-0.2.1.0.7z parts.";
    require(parts.size()<=5,error);
    U64 width=0;
    for(unsigned i=1;i<=5;++i){
        auto entry=parts.find(i);
        require(entry!=parts.end(),"Missing KOTOR1-0.2.1.0.7z.00"+std::to_string(i));
        auto size=fs::file_size(entry->second);
        if(i==1)width=size;
        require(size && (i==5?size<=width:width==size),error);
        outer.add(entry->second,0,size);
    }
    Metadata meta(outer);
    auto head=meta.read(0,32);
    Cursor h{head.data(),head.size()};
    require(h.text(6)=="7z\xbc\xaf\x27\x1c" && !h.read(1),error);
    h.skip(1);
    require(h.read(4)==update(0,head.data()+12,20),error);
    auto next=h.read(8),size=h.read(8);
    require(next>=22 && next<=outer.length-32 && size && size<=MiB && size==outer.length-32-next,error);
    auto header=meta.read(next+32,static_cast<size_t>(size));
    require(h.read(4)==update(0,header.data(),header.size()),error);
    const auto bound=next+32;
    auto scan=static_cast<size_t>((std::min)(next,8*MiB));
    auto tail=meta.read(bound-scan,scan);
    for(size_t i=scan-21;i>0;){
        --i;
        if(tail[i]!=0x50 || tail[i+1]!=0x4b || tail[i+2]!=5 || tail[i+3]!=6)continue;
        Cursor end{tail.data()+i,22};
        end.skip(4);
        if(end.read(4))continue;
        auto count=end.read(2);
        if(!count||end.read(2)!=count)continue;
        auto directory=end.read(4);
        auto offset=end.read(4);
        auto at=bound-scan+i;
        if(end.read(2)||directory<46*count||directory>32*MiB||directory+offset>at-32)continue;
        auto start=at-directory-offset;
        if(start>8*MiB || directory+offset+22>0xffffffffu)continue;
        auto sig=meta.read(start,4);
        if(sig==std::vector<Byte>{0x50,0x4b,3,4})return outer.slice(start,directory+offset+22);
    }
    throw std::runtime_error(error);
}
// A previous installer is an archive only. Read its directory to locate the
// uncompressed K1PACK01 volumes. All output names come from the checked inner
// catalog, never from ZIP paths. No desktop code is extracted.
using Source=std::map<std::string,Ranges>;
Source embedded(const Ranges& archive,std::vector<ZipEntry>* files=nullptr) {
    const auto length=archive.length;
    const char* error=files?"Use a single standard ZIP under 4 GiB with Store or Deflate compression":
        "Expected an intact classic MSIX with stored KOTOR1 data volumes";
    require(length>=22 && length<=0xffffffffu,error);
    Metadata meta(archive);
    auto part=[&](U64 pos,size_t n){
        require(pos<=length && n<=length-pos && n<=65557,error);
        return meta.read(pos,n);
    };
    const auto end=part(length-22,22);
    Cursor tail{end.data(),end.size()};
    require(tail.read(4)==0x06054b50 && !tail.read(4),error);
    const auto count=tail.read(2);
    require(count && count<32768 && count==tail.read(2),error);
    const auto size=tail.read(4),start=tail.read(4);
    require(start+size==length-22 && tail.read(2)==0 && size<=32*MiB,error);
    U64 at=start;
    Source src;
    for(U64 i=0;i<count;++i) {
        require(at+46<=length-22,error);
        auto b=part(at,46);
        Cursor d{b.data(),b.size()};
        require(d.read(4)==0x02014b50,error);
        d.read(4);
        const auto flags=d.read(2), method=d.read(2);
        d.read(4);const auto crc=static_cast<U32>(d.read(4));
        const auto stored=d.read(4),plainLen=d.read(4),names=d.read(2);
        const auto extras=d.read(2),comments=d.read(2);
        require(!d.read(2),error);
        d.read(6);
        const auto local=d.read(4);
        auto nameBytes=part(at+46,static_cast<size_t>(names));
        auto name=std::string(nameBytes.begin(),nameBytes.end());
        at+=46+names+extras+comments;
        require(at<=length-22,error);
        std::replace(name.begin(),name.end(),'\\','/');
        if(files){
            if(name.empty()||name.back()=='/')continue;
            auto dot=name.find_last_of('.');
            if(dot==std::string::npos||!resource(lower(name.substr(dot))))continue;
            require(names<=512&&!(flags&1)&&(method==8||(!method&&stored==plainLen))&&
                    plainLen<=2048*MiB&&local+30<=start,error);
        }else{
            name=lower(name);
            auto slash=name.find_last_of('/');
            if(slash!=std::string::npos) name.erase(0,slash+1);
            if(name.size()<7 || name.substr(name.size()-7)!=".k1pack")continue;
            require(!(flags&1)&&!method&&stored==plainLen&&stored>=headSize&&local+30<=start,error);
        }
        const auto l=part(local,30);
        Cursor c{l.data(),l.size()};
        require(c.read(4)==0x04034b50,error);
        c.read(2);
        require(c.read(2)==flags && c.read(2)==method,error);
        c.skip(16);
        require(c.read(2)==names && part(local+30,static_cast<size_t>(names))==nameBytes,error);
        const auto first=local+30+names+c.read(2);
        require(first+stored<=start,error);
        if(files)files->push_back({Item{plainLen,stored,crc,name,method==0},first});
        else require(src.size()<64&&src.emplace(name,archive.slice(first,stored)).second,error);
    }
    require(at==length-22 && (files?!files->empty():!src.empty()),error);
    return src;
}
class Reader {
    std::vector<Volume> volumes;
    size_t current = 0;
    U64 remaining = 0;
    std::ifstream in;
public:
    std::vector<Item> items;
    U64 total = 0;

    explicit Reader(const fs::path& zip) {
        std::vector<ZipEntry> entries;
        embedded(Ranges::file(zip),&entries);
        std::string prefix;
        bool found=false;
        for(const auto& entry:entries){
            auto key=lower(entry.item.name);
            auto slash=key.find_last_of('/');
            if(key.substr(slash==std::string::npos?0:slash+1)!="chitin.key")continue;
            require(!found,"Multiple installations inside ZIP.");
            found=true;
            if(slash!=std::string::npos)prefix=key.substr(0,slash+1);
        }
        require(found,"No chitin.key in game ZIP.");
        std::map<std::string,U64> paths;
        std::sort(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.start<b.start;});
        U64 end=0;
        for(auto& entry:entries){
            auto& item=entry.item;
            auto key=lower(item.name);
            if(key.compare(0,prefix.size(),prefix)!=0)continue;
            key.erase(0,prefix.size());
            item.name.erase(0,prefix.size());
            const auto slash=key.find('/');
            if(slash==std::string::npos){
                if(key!="chitin.key"&&key!="dialog.tlk"&&key!="patch.erf")continue;
                item.name=key;
            }else{
                const auto folder=key.substr(0,slash);
                static const std::set<std::string> folders={"data","modules","rims","lips","movies","streammusic",
                    "streamsounds","streamwaves","texturepacks","override"};
                if(!folders.count(folder))continue;
                item.name=(folder=="texturepacks"?"TexturePacks":folder=="override"?"Override":folder)+item.name.substr(slash);
            }
            safeName(item.name);
            require(paths.emplace(key,item.length).second,"Duplicate game entry in ZIP");
            require(entry.start>=end&&item.length<=maxData-total,"Incorrect ZIP lengths");
            end=entry.start+item.compressed;
            if(item.compressed)volumes.push_back({zip,entry.start,item.compressed});
            else require(item.stored&&item.length==0&&!item.crc,"Invalid empty ZIP entry");
            total+=item.length;
            items.push_back(std::move(item));
        }
        validate(paths);
    }

    Reader(const fs::path& base, bool single, const Source& src) {
        U64 stored = 0;
        unsigned count = 1;
        U32 indexSize = 0, crc = 0;
        std::vector<Byte> index;
        for (unsigned i = 1; i <= count; ++i) {
            const auto label = partName(i,single);
            const auto found = src.find(lower(label));
            require(src.empty() || found!=src.end(),"Missing embedded game volume "+label);
            if(src.empty())require(plain(base/label),"Missing "+label+". Upload every game part to the same folder.");
            const auto data=src.empty()?Ranges::file(base/label):found->second;
            Metadata meta(data);
            auto h=meta.read(0,headSize);
            Cursor c{h.data(),h.size()};
            require(c.text(8) == "K1PACK01" && c.read(2) == i, "Wrong game volume: " + label);
            auto n = static_cast<unsigned>(c.read(2));
            auto bytes = static_cast<U32>(c.read(4)), sum = static_cast<U32>(c.read(4));
            U64 size = c.read(8);
            if (i == 1) {
                require(n >= 1 && n <= 64 && (n == 1) == single && bytes > 4 && bytes <= 16 * MiB,
                        "Invalid volume count or index size: " + label);
                count = n;
                indexSize = bytes;
                crc = sum;
            }
            require(n == count && indexSize == bytes && crc == sum, "Mismatched " + label);
            U64 prefix = headSize + (i == 1 ? indexSize : 0);
            require(size && size <= maxStored - stored && prefix + size == data.length,
                    "Incomplete or oversized " + label);
            if (i == 1) {
                index=meta.read(headSize,indexSize);
                require(update(0,index.data(),index.size())==crc,"Damaged index in "+label);
            }
            stored += size;
            auto payload=data.slice(prefix,size);
            volumes.insert(volumes.end(),payload.spans.begin(),payload.spans.end());
        }
        Cursor c{index.data(),index.size()};
        U64 entries = c.read(4);
        require(entries && entries <= 100000, "Invalid game file count.");
        std::map<std::string,U64> paths;
        for (U64 i = 0; i < entries; ++i) {
            U64 length = c.read(8), compressed = c.read(8);
            auto check = static_cast<U32>(c.read(4));
            auto name = c.text(static_cast<size_t>(c.read(2)));
            safeName(name);
            require(paths.emplace(lower(name),length).second, "Duplicate game file " + name);
            require(length <= 2048 * MiB && length <= maxData - total &&
                    compressed && compressed <= stored, "Invalid lengths in game index.");
            total += length;
            stored -= compressed;
            items.push_back({length,compressed,check,name});
        }
        require(!stored && !c.left && total,
                "Incomplete KOTOR1 index.");
        validate(paths);
    }
    static void validate(const std::map<std::string,U64>& paths) {
        for (const char* s : {"dialog.tlk","chitin.key",
             "data/models.bif","data/scripts.bif","data/2da.bif","data/templates.bif","data/layouts.bif",
             "texturepacks/swpc_tex_gui.erf","texturepacks/swpc_tex_tpa.erf","data/sounds.bif",
             "streammusic/al_en_rmmtarlrg.wav","streammusic/57.wav","movies/hspace.bik","movies/01a.bik"}) {
            auto entry = paths.find(s);
            require(entry != paths.end() && entry->second != 0,
                    std::string("Incomplete KOTOR1 pack, missing or empty ") + s);
        }
        for(const char* code:campaign_modules){
            const auto prefix=std::string("modules/")+code;
            for(const auto& name:{prefix+".rim",prefix+"_s.rim"}){
                const auto found=paths.find(name);
                require(found!=paths.end() && found->second>0,
                        "Incomplete KOTOR1 pack, missing or empty "+name);
            }
        }
        // Reject file/directory collisions before creating any paths.
        for (const auto& entry : paths) {
            const auto& path = entry.first;
            for (auto p = path.find('/'); p != std::string::npos; p = path.find('/',p+1))
                require(!paths.count(path.substr(0,p)), "Invalid directory in game index.");
        }
    }

    void take(Byte* output, U64 n) {
        while (n) {
            if (!remaining) {
                require(current < volumes.size(), "Unexpected end of game pack.");
                const auto& v = volumes[current++];
                if(current==1||volumes[current-2].path!=v.path)in=std::ifstream(v.path,std::ios::binary);
                in.seekg(static_cast<std::streamoff>(v.start));
                remaining = v.size;
            }
            U64 amount = (std::min)(n,remaining);
            if (output) {
                in.read(reinterpret_cast<char*>(output),static_cast<std::streamsize>(amount));
                output += static_cast<size_t>(amount);
            } else {
                in.seekg(static_cast<std::streamoff>(amount),std::ios::cur);
            }
            require(bool(in), "Read failed in " + volumes[current-1].path.filename().string());
            n -= amount;
            remaining -= amount;
        }
    }
};
class Inflater {
public:
    z_stream z{};
    Inflater() { require(inflateInit2(&z,-MAX_WBITS) == Z_OK,"Cannot open DEFLATE stream."); }
    Inflater(const Inflater&) = delete;
    Inflater& operator=(const Inflater&) = delete;
    ~Inflater() { inflateEnd(&z); }
};
inline void install(Reader& reader, const fs::path& dest, std::ostream& log, const Progress& progress) {
    const fs::path marker = dest / ".k1-importing";
    const fs::path temp = dest / ".k1-unpacking";
    if (!existsHere(dest)) {
        std::error_code ec;
        auto disk = fs::space(dest.parent_path(),ec);
        if (!ec && disk.available < reader.total + 128 * MiB)
            throw std::runtime_error("Insufficient space for the game. Allow at least " +
                std::to_string((reader.total + 128 * MiB + MiB - 1) / MiB) + " MiB free.");
    }
    makeFolder(dest);
    const std::string signature = "K1PACK01\n";
    if (existsHere(marker)) {
        require(fs::is_regular_file(fs::symlink_status(marker)), "Invalid import marker.");
        const auto length = fs::file_size(marker);
        require(length <= signature.size(), "Unexpected import marker.");
        std::string saved(static_cast<size_t>(length),'\0');
        std::ifstream f(marker,std::ios::binary);
        require(f.read(saved.data(),static_cast<std::streamsize>(length)) &&
                signature.compare(0,saved.size(),saved) == 0, "Unexpected import marker.");
        f.close();
        // An interruption while creating the marker leaves a short prefix.
        // It cannot authorize deleting a temporary file from another install.
        if (saved.size() < signature.size()-1) {
            require(!existsHere(temp), "Incomplete import marker with an existing temporary file.");
            fs::remove(marker);
        } else if (existsHere(temp)) {
            require(fs::is_regular_file(fs::symlink_status(temp)), "Invalid import temporary file.");
            fs::remove(temp);
        }
    }
    if (!existsHere(marker)) {
        require(!existsHere(temp), "Existing .k1-unpacking file, refusing to replace it.");
        std::ofstream m(marker,std::ios::binary);
        m << signature;
        m.close();
        require(bool(m), "Cannot start game installation. Check free space.");
    }
    auto input = std::make_unique<Byte[]>(block);
    auto output = std::make_unique<Byte[]>(block);
    U64 done = 0, nextNotice = 0;
    int logged = -1;
    using Clock = std::chrono::steady_clock;
    auto nextRefresh = Clock::now();
    auto tick = [&](size_t n, const std::string& name) {
        done += n;
        // The progress callback also pumps CoreWindow events. Many small
        // files on slow storage can take seconds to reach the byte threshold.
        auto now = Clock::now();
        if (done < nextNotice && now < nextRefresh) return;
        nextNotice = done + 2 * MiB;
        nextRefresh = now + std::chrono::milliseconds(150);
        int pct = (std::min)(99,static_cast<int>(done * 100 / reader.total));
        if (pct / 5 != logged) {
            logged = pct / 5;
            log << "Installing KOTOR I " << pct << "% " << name << std::endl;
        }
        if (progress) progress(pct,"Installing KOTOR I  " + name);
    };
    std::set<fs::path> dirs;
    for (const auto& item : reader.items) {
        const auto name=lower(item.name);
        const auto ext=lower(fs::path(item.name).extension().string());
        if (name.rfind("miles/",0)==0 || ext==".exe" || ext==".dll") {
            reader.take(nullptr,item.compressed);
            tick(static_cast<size_t>(item.length),item.name);
            continue;
        }
        require(resource(ext),"Unsupported resource extension "+ext);
        fs::path relative(item.name), path = dest / relative;
        auto dir = dest;
        for (const auto& parent : relative.parent_path()) {
            dir /= parent;
            if (dirs.insert(dir).second) makeFolder(dir);
        }
        if (!item.length) tick(0,item.name);
        if (existsHere(path)) {
            // A resume only skips files that have been verified on disk.
            const auto conflict = "Different file already installed: " + item.name +
                                  ". Move it aside before retrying. Saves are untouched.";
            require(fs::is_regular_file(fs::symlink_status(path)) && fs::file_size(path) == item.length,
                    conflict);
            std::ifstream f(path,std::ios::binary);
            require(bool(f),conflict);
            U64 left = item.length;
            U32 sum = 0;
            while (left) {
                size_t n = static_cast<size_t>((std::min)(left,U64(block)));
                require(bool(f.read(reinterpret_cast<char*>(output.get()),n)),conflict);
                sum = update(sum,output.get(),n);
                left -= n;
                tick(n,item.name);
            }
            require(sum == item.crc,conflict);
            reader.take(nullptr,item.compressed);
            continue;
        }
        std::ofstream f(temp,std::ios::binary | std::ios::trunc);
        require(bool(f), "Cannot write game files. Check free space.");
        Inflater inflater;
        auto& z = inflater.z;
        U64 left = item.compressed, written = 0;
        U32 sum = 0;
        const std::string corrupt = "Damaged game pack at " + item.name;
        if(item.stored){
            while(left){
                size_t n=static_cast<size_t>((std::min)(left,U64(block)));
                reader.take(output.get(),n);
                f.write(reinterpret_cast<const char*>(output.get()),static_cast<std::streamsize>(n));
                require(bool(f),"Cannot write "+item.name+". Check free space.");
                sum=update(sum,output.get(),n);
                left-=n;written+=n;
                tick(n,item.name);
            }
        }else for (;;) {
            if (!z.avail_in && left) {
                auto n = static_cast<uInt>((std::min)(left,U64(block)));
                reader.take(input.get(),n);
                z.next_in = input.get();
                z.avail_in = n;
                left -= n;
            }
            z.next_out = output.get();
            z.avail_out = static_cast<uInt>(block);
            int rc = inflate(&z,Z_NO_FLUSH);
            size_t n = block - z.avail_out;
            require((rc == Z_OK || rc == Z_STREAM_END) && n <= item.length - written,corrupt);
            if (n) {
                f.write(reinterpret_cast<const char*>(output.get()),static_cast<std::streamsize>(n));
                require(bool(f), "Cannot write " + item.name + ". Check free space.");
                sum = update(sum,output.get(),n);
                written += n;
                tick(n,item.name);
            }
            if (rc == Z_STREAM_END) break;
        }
        f.close();
        require(bool(f), "Cannot finish " + item.name + ". Check free space.");
        require(!left && !z.avail_in && written == item.length && sum == item.crc,corrupt);
        require(!existsHere(path),"Game file appeared during installation: " + item.name);
        fs::rename(temp,path);
    }
    fs::remove(marker);
    log << "KOTOR I import complete, " << reader.items.size() << " files, " << done << " bytes." << std::endl;
    if (progress) progress(100,"KOTOR I installed");
}

// A manually copied KEY/TLK pair can arrive well before its BIFs and RIMs.
// Match the case-insensitive and flat Device Portal layouts of the loaders.
// Movies and music are optional for an already installed campaign.
bool ready(const fs::path& root) {
    if(!isFolder(root) || existsHere(root/".k1-importing"))return false;
    auto child=[](const fs::path& dir,const char* name){
        const auto direct=dir/name;
        if(existsHere(direct))return direct;
        for(const auto& file:fs::directory_iterator(dir)){
            const auto key=file.path().filename().generic_u8string();
            if(lower(std::string(key.begin(),key.end()))==name)return file.path();
        }
        return direct;
    };
    auto present=[&](const fs::path& dir,const char* name){
        const auto file=child(dir,name);
        return plain(file) && fs::file_size(file)>0;
    };
    if(!present(root,"chitin.key") || !present(root,"dialog.tlk"))return false;
    const auto data=child(root,"data");
    const bool nested=isFolder(data);
    for(const char* name:{"models.bif","scripts.bif","templates.bif","2da.bif","layouts.bif"}){
        const auto& folder=nested && existsHere(child(data,name)) ? data : root;
        if(!present(folder,name))return false;
    }
    const auto modules=child(root,"modules");
    // Scan the directory once. Match load_module's per-pair fallback:
    // a partial nested pair must not be silently mixed with flat files.
    using Files=std::map<std::string,bool>;
    auto scan=[](const fs::path& folder){
        Files result;
        for(const auto& entry:fs::directory_iterator(folder)){
            const auto key=entry.path().filename().generic_u8string();
            auto name=lower(std::string(key.begin(),key.end()));
            if(!name.ends_with(".rim"))continue;
            const bool valid=plain(entry.path()) && entry.file_size()>0;
            auto [pos,unique]=result.emplace(std::move(name),valid);
            if(!unique)pos->second=false;
        }
        return result;
    };
    const Files grouped=isFolder(modules)?scan(modules):Files{};
    Files flat;
    bool scanned=false;
    for(const char* code:campaign_modules){
        const auto area=std::string(code)+".rim",objects=std::string(code)+"_s.rim";
        const bool nestedPair=grouped.count(area) || grouped.count(objects);
        if(!nestedPair && !scanned){flat=scan(root);scanned=true;}
        const auto& files=nestedPair?grouped:flat;
        auto a=files.find(area),b=files.find(objects);
        if(a==files.end() || !a->second || b==files.end() || !b->second)return false;
    }
    return true;
}
} // namespace bundle


fs::path install_game(const fs::path& state,Progress progress) {
    using namespace bundle;
    const auto primary=state/"KOTOR1_PC",recovery=state/"KOTOR1_PC_Recovery";
    for(const auto& directory : {state/"KOTOR1",primary,state,recovery})
        if(ready(directory))return directory;
    const auto marked=[](const fs::path& p){return isFolder(p) && existsHere(p/".k1-importing");};
    // Only a recognized marker authorizes resuming a previous extraction.
    // Never merge an archive into an unmarked user directory. A failed
    // recovery can itself be resumed, even if the original was moved.
    auto destination=[&]{
        if(marked(primary))return primary;
        if(marked(recovery))return recovery;
        if(!isFolder(primary) || fs::is_empty(primary))return primary;
        require(!existsHere(recovery) || (isFolder(recovery) && fs::is_empty(recovery)),
                "KOTOR1_PC and KOTOR1_PC_Recovery both contain incomplete data. Move one aside and retry.");
        return recovery;
    };
    bool single=existsHere(state/partName(1,true));
    bool split=existsHere(state/partName(1,false));
    Source src;
    if(!single && !split){
        fs::path package;
        const std::string legacy="kotor1-0.2.1.0.7z.00";
        std::map<unsigned,fs::path> parts;
        for(const auto& file:fs::directory_iterator(state)) {
            auto name=lower(file.path().filename().string());
            auto ext=lower(file.path().extension().string());
            if(name.size()==legacy.size()+1 && name.rfind(legacy,0)==0) {
                require(plain(file.path()) && name.back()>='1' && name.back()<='5' &&
                        parts.emplace(static_cast<unsigned>(name.back()-'0'),file.path()).second,
                        "Unexpected or duplicate game archive part.");
            }
            if(plain(file.path())&&name.rfind("kotor1",0)==0&&(ext==".msix"||ext==".zip")){
                require(package.empty(),"Keep only one KOTOR1 ZIP or data MSIX in LocalState.");
                package=file.path();
            }
        }
        require(parts.empty() || package.empty(),"Keep only one game archive in LocalState.");
        if (package.empty() && parts.empty()) {
            for(unsigned i=2;i<=64;++i)
                require(!existsHere(state/partName(i,false)), "Missing KOTOR1_01.k1pack.");
            require(!marked(primary) && !marked(recovery),"Restore the data archive to resume installation.");
            return {};
        }
        if(lower(package.extension().string())==".zip"){
            if(progress)progress(0,"Reading game ZIP");
            Reader zip(package);
            const auto dest=destination();
            std::ostringstream log;
            install(zip,dest,log,progress);
            return dest;
        }
        if(!parts.empty() && progress)progress(0,"Checking five game archive parts");
        src=embedded(parts.empty()?Ranges::file(package):legacyParts(parts));
        single=src.count(lower(partName(1,true)))!=0;
        split=src.count(lower(partName(1,false)))!=0;
    }
    require(single!=split, "Supply KOTOR1.k1pack or all numbered KOTOR1 parts together.");
    if(progress) progress(0,"Checking game files");
    Reader reader(state,single,src);
    const auto dest=destination();
    std::ostringstream log;
    install(reader,dest,log,progress);
    return dest;
}
} // namespace k1
