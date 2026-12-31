#include "pack.hpp"
#include <fstream>
#include <stdexcept>
#include <cstdint>
#include <array>
#include <algorithm>
namespace k1 {
namespace fs=std::filesystem;
std::vector<std::string> pack_names() {
    std::vector<std::string> files={"chitin.key","dialog.tlk","data/2da.bif","data/layouts.bif",
        "modules/end_m01aa.rim","modules/end_m01aa_s.rim"};
    for (auto room:{"01a","02a","03a","04a","05a","06a","06b","07a","07b","08a","08b","08c","08d","09","10"})
        for (auto ext:{".mdl",".mdx",".wok"}) files.push_back(std::string("Override/m01aa_")+room+ext);
    return files;
}
namespace {
std::uint32_t number(std::istream& in) {
    std::uint32_t n=0;
    for(unsigned i=0;i<4;++i) {
        int c=in.get();
        if(c<0) throw std::runtime_error("Incomplete K1 PC pack");
        n|=std::uint32_t(c)<<(8*i);
    }
    return n;
}
constexpr auto crc_table() {
    std::array<std::uint32_t,256> t{};
    for(std::uint32_t i=0;i<t.size();++i) {
        auto v=i;
        for(int j=0;j<8;++j) v=(v>>1)^((v&1u)?0xedb88320u:0u);
        t[i]=v;
    }
    return t;
}
}
void unpack_pc(const fs::path& file,const fs::path& destination) {
    std::ifstream in(file,std::ios::binary);
    char header[8];
    const auto files=pack_names();
    if(!in.read(header,8)||std::string(header,8)!="K1PC0002"||number(in)!=files.size())
        throw std::runtime_error("Select the K1 PC native data pack");
    if(!fs::create_directory(destination)) throw std::runtime_error("Need an empty new import directory");
    try {
        constexpr auto table=crc_table();
        std::array<char,32768> buf;
        std::uint64_t total=0;
        for (const auto& name:files) {
            auto left=number(in);
            const auto expected=number(in);
            total+=left;
            if(!left||left>32u*1024*1024||total>96u*1024*1024)
                throw std::runtime_error("Invalid PC pack sizes");
            const auto outpath=destination/name;
            fs::create_directories(outpath.parent_path());
            std::ofstream out(outpath,std::ios::binary);
            std::uint32_t crc=~0u;
            while(left) {
                const auto n=std::min(left,std::uint32_t(buf.size()));
                if(!in.read(buf.data(),n)) throw std::runtime_error("Truncated PC pack");
                out.write(buf.data(),n);
                for(unsigned i=0;i<n;++i)
                    crc=table[(crc^static_cast<unsigned char>(buf[i]))&255]^(crc>>8);
                left-=n;
            }
            out.close();
            if(!out || ~crc!=expected) throw std::runtime_error("Import failed for "+name);
        }
        if(in.peek()!=std::char_traits<char>::eof() || in.bad()) throw std::runtime_error("Unexpected PC pack data");
    } catch(...) {
        std::error_code ec;
        fs::remove_all(destination,ec);
        throw;
    }
}
}
