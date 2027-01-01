// SPDX-License-Identifier: GPL-3.0-or-later
#include "ncs_util.hpp"
#include "resources.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>

namespace k1::ncs {
namespace {
using Text = std::string_view;
using I32 = std::int32_t;
using U32 = std::uint32_t;
constexpr double radians = 0.017453292519943295;

// Use explicit bounded draws for identical dice sequences on MSVC and GCC.
// This shares the world RNG. It is not a reproduction of the PC CRT sequence.
I32 pick(std::mt19937& rng,I32 limit) {
    if(!limit) return 0;
    const U32 width=limit<0?0u-static_cast<U32>(limit):static_cast<U32>(limit);
    const U32 lower=(0u-width)%width;
    U32 draw;
    do {draw=static_cast<U32>(rng());} while(draw<lower);
    const I32 value=static_cast<I32>(draw%width);
    return limit<0?-value:value;
}

std::string hex(U32 n,bool prefix) {
    std::array<char,8> buf{};
    auto result=std::to_chars(buf.data(),buf.data()+buf.size(),n,16);
    std::string text(buf.data(),result.ptr);
    if(prefix) text="0x"+std::string(8-text.size(),'0')+text;
    return text;
}

std::string decimal(float n,int width,int precision) {
    width=std::clamp(width,0,18);
    precision=std::clamp(precision,0,9);
    std::array<char,64> buf{};
    auto result=std::to_chars(buf.data(),buf.data()+buf.size(),n,std::chars_format::fixed,precision);
    if(result.ec!=std::errc{}) return {};
    std::string text(buf.data(),result.ptr);
    // The race meter and scoreboard scripts strip the terminal point from
    // zero-precision values before selecting a numbered animation.
    if(!precision&&std::isfinite(n))text.push_back('.');
    if(text.size()<static_cast<std::size_t>(width))
        text.insert(0,static_cast<std::size_t>(width)-text.size(),' ');
    return text;
}
template<class T> T number(Text text) {
    const auto first=text.find_first_not_of(" \r\n\t\f\v");
    if(first==Text::npos) return 0;
    text.remove_prefix(first);
    if(text.front()=='+') text.remove_prefix(1);
    T value{};
    const auto r=std::from_chars(text.data(),text.data()+text.size(),value);
    return r.ec==std::errc{} && std::isfinite(value)?value:T{};
}

// TLK content is UTF-8 in memory. Count the single-byte characters from the
// PC edition without cutting through a multi-byte typographic quote.
std::size_t length(Text text) {
    return static_cast<std::size_t>(std::count_if(text.begin(),text.end(),[](char ch){
        return (static_cast<unsigned char>(ch)&0xc0)!=0x80;
    }));
}
std::size_t byte_at(Text text,std::size_t index) {
    for(std::size_t i=0;i<text.size();++i) {
        if((static_cast<unsigned char>(text[i])&0xc0)==0x80) continue;
        if(!index) return i;
        --index;
    }
    return text.size();
}
Value slice(Text text,I32 start,I32 count) {
    if(start<0 || count<1) return Value::string({});
    const auto a=byte_at(text,static_cast<std::size_t>(start));
    const auto b=byte_at(text,static_cast<std::size_t>(start)+static_cast<std::size_t>(count));
    return Value::string(text.substr(a,b-a));
}
} // namespace

bool utility(const Call& c,Value& out,std::mt19937& rng,const Resources& db,unsigned minutes_per_hour) {
    const auto n=c.name;
    auto i=[&](std::size_t j=0){return c.args.at(j).i;};
    auto f=[&](std::size_t j=0){return c.args.at(j).f;};
    auto s=[&](std::size_t j=0)->const std::string& {return c.args.at(j).s;};
    auto integer=[&](I32 v){out=Value::integer(v);return true;};
    auto real=[&](double v){out=Value::real(static_cast<float>(v));return true;};
    auto str=[&](Text t){out=Value::string(t);return true;};
    if(n=="Random") return integer(pick(rng,i()));
    if(n.size()>1 && n.front()=='d' && n[1]>='0' && n[1]<='9') {
        constexpr std::array<int,9> sides={2,3,4,6,8,10,12,20,100};
        const int die=number<int>(n.substr(1));
        if(std::find(sides.begin(),sides.end(),die)==sides.end()) return false;
        const auto count=std::max(1,i());
        if(count>10000) throw Error("Dice count too large");
        int result=0;
        for(int j=0;j<count;++j) result+=1+pick(rng,die);
        return integer(result);
    }
    if(n=="GetStringLength") return integer(static_cast<I32>(length(s())));
    if(n=="GetStringUpperCase" || n=="GetStringLowerCase") {
        auto text=s();
        for(char& ch:text) {
            if(n=="GetStringUpperCase" && ch>='a' && ch<='z') ch=static_cast<char>(ch-'a'+'A');
            if(n=="GetStringLowerCase" && ch>='A' && ch<='Z') ch=static_cast<char>(ch-'A'+'a');
        }
        return str(text);
    }
    if(n=="GetStringLeft" || n=="GetStringRight" || n=="GetSubString") {
        if(n=="GetSubString") out=slice(s(),i(1),i(2));
        else {
            const auto start=n=="GetStringRight"?
                std::max(0,static_cast<I32>(length(s()))-std::max(0,i(1))):0;
            out=slice(s(),start,i(1));
        }
        return true;
    }
    if(n=="InsertString") {
        if(i(2)<0 || static_cast<std::size_t>(i(2))>length(s())) return str({});
        auto text=s();
        text.insert(byte_at(text,static_cast<std::size_t>(i(2))),s(1));
        return str(text);
    }
    if(n=="FindSubString") {
        auto at=s().find(s(1));
        return integer(at==std::string::npos?-1:static_cast<I32>(length(Text(s()).substr(0,at))));
    }
    if(n=="GetStringByStrRef") {
        if(i()<0) return str({});
        try {return str(db.text(static_cast<U32>(i())));}
        catch(const std::runtime_error&) {return str({});}
    }
    if(n=="FloatToString") return str(decimal(f(),i(1),i(2)));
    if(n=="IntToString") return str(std::to_string(i()));
    if(n=="IntToHexString") return str(hex(static_cast<U32>(i()),true));
    if(n=="ObjectToString") {
        auto id=c.args.at(0).object;
        return str(hex(id==invalid?0x7f000000u:id,false));
    }
    if(n=="StringToInt") return integer(number<I32>(s()));
    if(n=="StringToFloat") return real(number<float>(s()));
    if(n=="IntToFloat") return real(i());
    if(n=="FloatToInt") {
        if(!std::isfinite(f()) || static_cast<double>(f())>std::numeric_limits<I32>::max() ||
           static_cast<double>(f())<std::numeric_limits<I32>::min())
            return integer(std::numeric_limits<I32>::min());
        return integer(static_cast<I32>(f()));
    }
    if(n=="abs") return integer(i()==std::numeric_limits<I32>::min()?i():std::abs(i()));
    if(n=="fabs") return real(std::abs(f()));
    if(n=="sin") return real(std::sin(f()*radians));
    if(n=="cos") return real(std::cos(f()*radians));
    if(n=="tan") return real(std::tan(f()*radians));
    if(n=="acos") return real(std::abs(f())<=1?std::acos(double(f()))/radians:0);
    if(n=="asin") return real(std::abs(f())<=1?std::asin(double(f()))/radians:0);
    if(n=="atan") return real(std::atan(double(f()))/radians);
    if(n=="log") return real(f()>0?std::log(f()):0);
    if(n=="sqrt") return real(f()>=0?std::sqrt(f()):0);
    if(n=="pow") {
        const auto x=std::pow(f(),f(1));
        return real(std::isfinite(x)?x:0);
    }
    if(n=="Vector") {out=Value::vector(f(),f(1),f(2));return true;}
    if(n=="AngleToVector") {
        const auto angle=f()*radians;
        out=Value::vector(static_cast<float>(std::cos(angle)),static_cast<float>(std::sin(angle)),0);
        return true;
    }
    if(n=="VectorToAngle") {
        const auto v=c.args.at(0).v;
        if(!v.x && !v.y) return real(0);
        const auto angle=std::atan2(double(v.y),double(v.x))/radians;
        return real(angle<0?angle+360:angle);
    }
    if(n=="VectorMagnitude" || n=="VectorNormalize") {
        const auto v=c.args.at(0).v;
        const float len=std::hypot(v.x,v.y,v.z);
        if(n=="VectorMagnitude") return real(len);
        out=len>0?Value::vector(v.x/len,v.y/len,v.z/len):Value::vector(0,0,0);
        return true;
    }
    if(n=="FeetToMeters") return real(f()*.3048);
    if(n=="YardsToMeters") return real(f()*.9144);
    // The shipped PC 1.03 conversion differs from older declaration comments.
    if(n=="RoundsToSeconds") return real(i()*3.0);
    if(n=="TurnsToSeconds") return real(i()*30.0);
    if(n=="HoursToSeconds") return real(i()*60.0*minutes_per_hour);
    if(n=="PrintString" || n=="PrintInteger" || n=="PrintFloat" || n=="PrintObject" || n=="PrintVector") {
        // Debug output is intentionally not forwarded to the player's UI.
        out={};return true;
    }
    return false;
}
} // namespace k1::ncs
