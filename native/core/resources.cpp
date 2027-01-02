#include "resources.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>

namespace k1 {
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using Paths = std::map<std::string, fs::path>;
constexpr std::uint64_t MiB = 1024 * 1024;
constexpr std::uint16_t tableType = 2017;

void check(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

// Every read is bounded before seeking or allocating. No raw structure casts,
// signed byte shifts, host pointers, or 32-bit additions of file offsets.
void range(std::uint64_t size, std::uint64_t off, std::uint64_t len) {
    check(off <= size && len <= size - off, "Truncated or invalid PC resource range");
}

std::uint16_t le16(const Bytes& b, std::size_t off) {
    range(b.size(), off, 2);
    return static_cast<std::uint16_t>(b[off] | (b[off+1] << 8));
}

std::uint32_t le32(const Bytes& b, std::size_t off) {
    range(b.size(), off, 4);
    return le16(b, off) | (static_cast<std::uint32_t>(le16(b, off+2)) << 16);
}

void magic(const Bytes& b, std::string_view s, const char* error) {
    check(b.size() >= s.size() && std::equal(s.begin(), s.end(), b.begin()), error);
}

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return s;
}

std::string field(const Bytes& b, std::size_t at, std::size_t size) {
    range(b.size(), at, size);
    std::string value(b.begin()+at, b.begin()+at+size);
    if (const auto end = value.find('\0'); end != std::string::npos) value.resize(end);
    return lower(value);
}

class File {
public:
    explicit File(const fs::path& path) : file_(path, std::ios::binary | std::ios::ate) {
        check(file_.is_open(), "Cannot open PC resource");
        const std::streamoff end = file_.tellg();
        check(end >= 0, "Cannot measure PC resource");
        size = static_cast<std::uint64_t>(end);
    }

    Bytes part(std::uint64_t at, std::uint64_t len, std::uint64_t limit) {
        range(size, at, len);
        check(len <= limit, "PC resource exceeds read limit");
        Bytes out(static_cast<std::size_t>(len));
        if (len) {
            file_.seekg(static_cast<std::streamoff>(at));
            file_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(len));
            check(static_cast<bool>(file_), "Cannot read PC resource");
        }
        return out;
    }
    std::uint64_t size = 0;
private:
    std::ifstream file_;
};

// Resolve files by directory inventory. No path obtained from a KEY entry or
// caller is ever appended to a filesystem path, even if it contains "..".
Paths list(const fs::path& dir, bool includeDirectories) {
    Paths paths;
    for (const auto& e : fs::directory_iterator(dir)) {
        const auto status = e.symlink_status();
        if (!fs::is_regular_file(status) && !(includeDirectories && fs::is_directory(status))) continue;
        const auto filename = e.path().filename().generic_u8string();
        std::string name(filename.begin(), filename.end());
        check(paths.emplace(lower(name), e.path()).second, "Ambiguous case-insensitive file name");
    }
    return paths;
}

const fs::path& required(const Paths& paths, const std::string& name) {
    const auto item = paths.find(name);
    if (item == paths.end()) throw std::runtime_error("Missing PC file: " + name);
    return item->second;
}

// Known loose resource types. Unknown numeric IDs can still be read from BIF.
const char* extension(std::uint16_t type) {
    static const std::map<int, const char*> names{
        {3,"tga"}, {4,"wav"}, {10,"txt"}, {2002,"mdl"}, {2009,"nss"}, {2010,"ncs"},
        {2012,"are"}, {2014,"ifo"}, {2016,"wok"}, {tableType,"2da"}, {2022,"txi"},
        {2023,"git"}, {2025,"uti"}, {2027,"utc"}, {2029,"dlg"}, {2032,"utt"},
        {2033,"dds"}, {2035,"uts"}, {2036,"ltr"}, {2037,"gff"}, {2040,"ute"},
        {2042,"utd"}, {2044,"utp"}, {2047,"gui"}, {2051,"utm"}, {2052,"dwk"},
        {2053,"pwk"}, {2056,"jrl"}, {2058,"utw"}, {2060,"ssf"}, {3007,"tpc"},
        {3008,"mdx"}, {3009,"rsv"}, {3010,"sig"}, {3011,"mab"}, {3000,"lyt"},
        {3001,"vis"}, {3002,"rim"}, {3003,"pth"}, {3004,"lip"}, {3005,"bwm"}, {3006,"txb"}
    };
    const auto hit = names.find(type);
    return hit == names.end() ? nullptr : hit->second;
}

std::string english(const std::uint8_t* bytes, std::size_t length) {
    // English dialogue uses Windows-1252, including smart quotes.
    constexpr std::uint16_t cp1252[32] = {
        0x20ac,0xfffd,0x201a,0x0192,0x201e,0x2026,0x2020,0x2021,
        0x02c6,0x2030,0x0160,0x2039,0x0152,0xfffd,0x017d,0xfffd,
        0xfffd,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
        0x02dc,0x2122,0x0161,0x203a,0x0153,0xfffd,0x017e,0x0178
    };
    std::string out;
    out.reserve(length);
    for (std::size_t i=0; i<length; ++i) {
        std::uint16_t c = bytes[i];
        if (c >= 128 && c < 160) c = cp1252[c-128];
        if (c < 128) out.push_back(static_cast<char>(c));
        else {
            if (c >= 2048) {
                out.push_back(static_cast<char>(0xe0 | (c >> 12)));
                out.push_back(static_cast<char>(0x80 | ((c >> 6) & 63)));
            } else out.push_back(static_cast<char>(0xc0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 63)));
        }
    }
    return out;
}
} // namespace

// Only indexed NCS records are cached. Module scripts and loose overrides
// have already taken precedence. Each installation owns its own cache, and
// readers get independent buffers. No file I/O runs under the cache lock.
struct Resources::ScriptCache {
    struct Entry { fs::file_time_type modified; Bytes data; };
    std::map<std::uint32_t,Entry> entries;
    std::size_t bytes = 0;
    std::mutex mutex;

    void store(std::uint32_t id,fs::file_time_type modified,const Bytes& data) {
        constexpr std::size_t budget = 4 * MiB;
        if (data.empty() || data.size() > budget) return;
        std::lock_guard lock(mutex);
        if (entries.contains(id)) return; // Another reader filled it.
        if (entries.size() >= 256 || data.size() > budget - bytes) {
            entries.clear();
            bytes = 0;
        }
        entries.emplace(id,Entry{modified,data});
        bytes += data.size();
    }
};

Resources::Resources(const std::filesystem::path& root)
    : scripts_(std::make_shared<ScriptCache>()), root_(root) {
    const auto files = list(root, true);
    File key(required(files, "chitin.key"));
    const Bytes raw = key.part(0, key.size, 16 * MiB);
    magic(raw, "KEY V1  ", "Unsupported chitin.key version");
    const auto n = le32(raw, 8), count = le32(raw, 12);
    const std::size_t archives = le32(raw, 16), entries = le32(raw, 20);
    check(n && n <= 4096 && count && count <= 500000 && archives >= 64, "Invalid KEY header");
    range(raw.size(), entries, 22ull * count);
    range(entries, archives, 12ull * n);
    std::set<std::string> seen;
    for (std::size_t i=0; i<n; ++i) {
        const auto pos = archives + 12*i;
        const auto offset = le32(raw, pos+4);
        const auto length = le16(raw, pos+8);
        check(offset >= archives + 12*n && length <= 260, "Invalid KEY filename offset");
        range(entries, offset, length);
        auto name = field(raw, offset, length);
        std::replace(name.begin(), name.end(), '\\', '/');
        check(name.size() > 9 && name.compare(0,5,"data/") == 0 &&
              name.compare(name.size()-4,4,".bif") == 0 &&
              name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-",5) == name.size()-4,
              "Invalid KEY data path");
        name.erase(0,5);
        check(seen.insert(name).second, "Repeated BIF name in KEY");
        archives_.push_back({name, le32(raw, pos)});
    }
    std::set<std::uint32_t> ids;
    for (std::size_t i=0; i<count; ++i) {
        const auto pos = entries + 22*i;
        auto ref = field(raw, pos, 16);
        const auto type = le16(raw, pos+16);
        const auto id = le32(raw, pos+18);
        check(!ref.empty() && (id >> 20) < n && ids.insert(id).second, "Bad KEY resource ID");
        check(index_.emplace(std::make_pair(ref,type),id).second, "Duplicate KEY resource");
    }
    if (files.count("data")) data_ = list(files.at("data"), false);
    // Xbox Device Portal may place a compact data set in a single folder.
    // Installed data/ wins if both layouts contain a BIF of the same name.
    for (const auto& archive : archives_) {
        const auto hit = files.find(archive.name);
        if (hit != files.end() && fs::is_regular_file(hit->second))
            data_.emplace(hit->first,hit->second);
    }
    if (files.count("override")) overrides_ = list(files.at("override"), false);
    // The PC menu lives in its own pair of archives outside chitin.key.
    // Keep those paths separate from loose MDL/MDX replacements.
    if (files.count("rims")) {
        auto rims=list(files.at("rims"),false);
        for (const char* name:{"mainmenu.rim","mainmenudx.rim"})
            if (auto it=rims.find(name);it!=rims.end())
                overrides_.emplace(std::string("rims/")+name,it->second);
    }

    if (files.count("dialog.tlk")) {
        File dialog(files.at("dialog.tlk"));
        dialog_ = dialog.part(0, dialog.size, 64 * MiB);
        magic(dialog_, "TLK V3.0", "Unsupported dialog.tlk version");
        check(le32(dialog_, 8) == 0, "Expected the English PC dialog.tlk");
        strings_ = le32(dialog_, 12);
        textOffset_ = le32(dialog_, 16);
        check(textOffset_ <= dialog_.size(), "Invalid TLK text offset");
        range(textOffset_, 20, 40ull * strings_);
        for (std::size_t i=0; i<strings_; ++i) {
            const auto pos = 20 + 40*i;
            range(dialog_.size()-textOffset_, le32(dialog_,pos+28), le32(dialog_,pos+32));
        }
    }
}

std::string Resources::text(std::uint32_t ref) const {
    if (ref == 0xffffffffu) return {};
    check(!dialog_.empty(), "Missing PC file: dialog.tlk");
    check(ref < strings_, "Invalid TLK text reference");
    const auto pos = 20 + 40ull*ref;
    if (!(le32(dialog_,pos) & 1)) return {};
    const auto len = le32(dialog_,pos+32);
    check(len <= MiB, "TLK string too large");
    return english(dialog_.data() + textOffset_ + le32(dialog_,pos+28),len);
}

std::string Resources::sound(std::uint32_t ref) const {
    if(ref==0xffffffffu) return {};
    check(ref<strings_,"Invalid TLK sound reference");
    const std::size_t pos=20+40ull*ref;
    return (le32(dialog_,pos)&2)?field(dialog_,pos+4,16):std::string{};
}

std::vector<std::string> Resources::names(std::uint16_t type) const {
    std::vector<std::string> result;
    for(const auto& it:index_)if(it.first.second==type)result.push_back(it.first.first);
    return result;
}

bool Resources::has(std::string ref, std::uint16_t type) const {
    ref=lower(std::move(ref));
    if (const auto ext=extension(type))
        if (overrides_.count(ref+"."+ext)) return true;
    if (ref=="mainmenu"&&(type==2002||type==3008)&&
        overrides_.count(type==2002?"rims/mainmenu.rim":"rims/mainmenudx.rim"))return true;
    const auto it=index_.find({ref,type});
    return it!=index_.end() && data_.count(archives_[it->second>>20].name)!=0;
}

std::vector<std::uint8_t> Resources::read(std::string ref, std::uint16_t type) const {
    check(!ref.empty() && ref.size() <= 16 && ref.find_first_of("/\\:") == std::string::npos &&
          ref.find('\0') == std::string::npos, "Invalid PC resource name");
    ref = lower(ref);
    const auto limit = (type == tableType ? 8 : 128) * MiB;
    if (const auto ext = extension(type)) {
        const auto hit = overrides_.find(ref + "." + ext);
        if (hit != overrides_.end()) {
            File f(hit->second);
            return f.part(0, f.size, limit);
        }
    }
    if (ref=="mainmenu"&&(type==2002||type==3008)) {
        const auto archive=overrides_.find(type==2002?"rims/mainmenu.rim":"rims/mainmenudx.rim");
        if (archive!=overrides_.end()) {
            File file(archive->second);
            const auto header=file.part(0,120,120);
            magic(header,"RIM V1.0","Unsupported menu archive version");
            const auto count=le32(header,12),offset=le32(header,16);
            check(count&&count<=65536&&offset>=120,"Invalid menu directory");
            const auto index=file.part(offset,count*32ull,2*MiB);
            for (std::size_t p=0;p<index.size();p+=32) {
                if (le32(index,p+16)!=type||field(index,p,16)!=ref)continue;
                const auto start=le32(index,p+24),size=le32(index,p+28);
                check(start>=offset+index.size()&&size,"Invalid menu model");
                return file.part(start,size,limit);
            }
            throw std::runtime_error("Missing menu model");
        }
    }
    const auto hit = index_.find({ref,type});
    if (hit == index_.end()) throw std::runtime_error("PC resource not found: " + ref);
    const auto id = hit->second;
    const auto& archive = archives_[id >> 20];
    const auto& path = required(data_,archive.name);
    fs::file_time_type modified{};
    bool cacheable = false;
    if (type == 2010) {
        // Re-open changed BIFs through the normal checked path. On storage
        // without timestamps, fall back to reading the record every time.
        std::error_code ec;
        modified = fs::last_write_time(path,ec);
        cacheable = !ec && fs::file_size(path,ec) == archive.size && !ec;
        std::lock_guard lock(scripts_->mutex);
        auto previous = scripts_->entries.find(id);
        if (previous != scripts_->entries.end()) {
            if (cacheable && previous->second.modified == modified) return previous->second.data;
            scripts_->bytes -= previous->second.data.size();
            scripts_->entries.erase(previous);
        }
    }
    File file(path);
    check(file.size == archive.size, "Archive length differs from KEY");
    const auto header = file.part(0,20,20);
    magic(header, "BIFFV1  ", "Unsupported BIF version");
    const auto count = le32(header,8);
    const auto slot = id & 0xfffffu;
    const auto start = le32(header,16);
    check(slot < count && count <= 0x100000u && !le32(header,12) && start >= 20, "Invalid BIF index");
    range(file.size,start,16ull * count);
    const auto record = file.part(start + 16ull*slot,16,16);
    check(le32(record,0) == id && le32(record,12) == type, "KEY and BIF disagree");
    const auto offset = le32(record,4);
    check(offset >= start + 16ull*count, "BIF payload overlaps index");
    auto payload = file.part(offset,le32(record,8),limit);
    if (cacheable) scripts_->store(id,modified,payload);
    return payload;
}

TwoDA Resources::table(std::string ref) const {
    return TwoDA(read(std::move(ref),tableType));
}

TwoDA::TwoDA(const std::vector<std::uint8_t>& b) {
    magic(b, "2DA V2.b\n", "Expected binary 2DA V2.b");
    check(b.size() <= 8 * MiB, "Oversized 2DA");
    std::size_t pos = 9;
    auto token = [&]() {
        const auto begin = pos;
        while (pos < b.size() && b[pos] && b[pos] != '\t') ++pos;
        check(pos < b.size() && b[pos] == '\t' && pos - begin <= 1024, "Invalid 2DA label");
        std::string value(b.begin()+begin,b.begin()+pos);
        ++pos;
        return value;
    };
    while (pos < b.size() && b[pos]) {
        const auto name = lower(token());
        check(!name.empty() && columns_.size() < 2048 &&
              columns_.emplace(name,columns_.size()).second, "Invalid or duplicate 2DA column");
    }
    check(!columns_.empty() && pos < b.size(), "Missing 2DA columns");
    ++pos;
    const auto n = le32(b,pos);
    pos += 4;
    const auto count = static_cast<std::size_t>(n)*columns_.size();
    check(n <= 100000 && count <= 2000000, "Oversized 2DA dimensions");
    range(b.size(),pos,n + count*2 + 2);
    for (std::size_t i=0; i<n; ++i) labels_.push_back(token());
    range(b.size(),pos,2*count+2);
    const auto start = pos + 2*count + 2;
    const auto bytes = le16(b,start-2);
    range(b.size(),start,bytes);

    // Decode each distinct pool entry once, even when every row reuses it.
    // This bounds memory amplification from a malicious shared long string.
    std::vector<int> ids(bytes,-1);
    for (std::size_t i=0; i<bytes;) {
        const auto begin = i;
        ids[i] = static_cast<int>(values_.size());
        while (i<bytes && b[start+i]) ++i;
        check(i < bytes, "Unterminated 2DA value");
        values_.push_back(english(b.data()+start+begin,i-begin));
        ++i;
    }
    cells_.reserve(count);
    for (std::size_t i=0; i<count; ++i) {
        const auto off = le16(b,pos + 2*i);
        check(off < bytes && ids[off] >= 0, "Invalid 2DA cell offset");
        cells_.push_back(static_cast<std::uint16_t>(ids[off]));
    }
}

bool TwoDA::has(std::string name) const {
    return columns_.count(lower(std::move(name))) != 0;
}

const std::string& TwoDA::label(std::size_t row) const {
    check(row < rows(), "Invalid 2DA row");
    return labels_[row];
}

const std::string& TwoDA::get(std::size_t row, std::string name) const {
    check(row < rows(), "Invalid 2DA row");
    const auto hit = columns_.find(lower(name));
    if (hit == columns_.end()) throw std::runtime_error("Missing 2DA column: " + name);
    return values_[cells_[row*columns_.size()+hit->second]];
}

int TwoDA::integer(std::size_t row, std::string name, int fallback) const {
    const auto& value = get(row,std::move(name));
    const auto last = value.data()+value.size();
    int out = 0;
    const auto parsed = std::from_chars(value.data(),last,out);
    return parsed.ec == std::errc{} && parsed.ptr == last ? out : fallback;
}
} // namespace k1
