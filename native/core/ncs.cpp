// SPDX-License-Identifier: GPL-3.0-or-later
// Interpreter for the PC game's own NCS scripts. Command order and argument
// metadata are read from the installation, never linked from a game executable.
#include "ncs.hpp"
#include "resources.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <limits>
#include <map>
#include <utility>

namespace k1::ncs {
namespace {
using U8 = std::uint8_t;
using U16 = std::uint16_t;
using U32 = std::uint32_t;
using I32 = std::int32_t;
using Size = std::size_t;
using Text = std::string_view;
using K = Kind;
constexpr Size code_start = 13;
constexpr Size max_program = 4*1024*1024;
constexpr Size max_string = 65535;
constexpr Size max_string_storage = 4*1024*1024;
constexpr Size max_words = 65536;

void need(bool ok, const char* reason) {
    if (!ok) throw Error(reason);
}

Text trim(Text t) {
    constexpr Text spaces = " \r\n\t";
    const auto a = t.find_first_not_of(spaces);
    return a == Text::npos ? Text{} : t.substr(a,t.find_last_not_of(spaces)-a+1);
}

Text word(Text& text) {
    text = trim(text);
    const auto end = text.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
    const auto part = text.substr(0,end);
    text.remove_prefix(part.size());
    text = trim(text);
    return part;
}

K type(Text name) {
    if (name=="void") return K::Void;
    if (name=="int" || name=="INT") return K::Int;
    if (name=="float") return K::Float;
    if (name=="string") return K::String;
    if (name=="object" || name=="OBJECT_ID") return K::Object;
    if (name=="vector") return K::Vector;
    if (name=="action") return K::Action;
    if (name=="effect") return K::Effect;
    if (name=="event") return K::Event;
    if (name=="location") return K::Location;
    if (name=="talent") return K::Talent;
    throw Error("Unknown script type: " + std::string(name));
}

std::string strip_comments(Text data) {
    need(!data.empty() && data.size() <= max_program, "Invalid command declaration file");
    std::string out;
    out.reserve(data.size());
    bool literal = false;
    for (Size j=0; j<data.size(); ) {
        if (!literal && data.substr(j,2)=="//") {
            j=data.find('\n',j+2);
            out.push_back(' ');
        } else if (!literal && data.substr(j,2)=="/*") {
            const auto end=data.find("*/",j+2);
            need(end!=Text::npos,"Unclosed script comment");
            j=end+2;
            out.push_back(' ');
        } else {
            if(data[j]=='"') literal=!literal;
            out.push_back(data[j++]);
        }
    }
    need(!literal,"Unclosed string literal");
    return out;
}

std::vector<Signature> declarations(Text data) {
    auto clean = strip_comments(data);
    std::vector<Signature> functions;
    std::map<Text,Text> constants;
    Text rest = clean;
    while (!rest.empty()) {
        auto end=rest.find(';');
        if(end==Text::npos) break;
        Text stmt=trim(rest.substr(0,end));
        rest.remove_prefix(end+1);
        auto ret=word(stmt);
        if(ret=="const") ret=word(stmt);
        const auto name=word(stmt);
        if(name.empty() || stmt.empty()) continue;
        if(stmt.front()=='=') {
            constants[name]=trim(stmt.substr(1));
            continue;
        }
        if(stmt.front()!='(') continue;
        need(stmt.back()==')' && functions.size()<65536,"Malformed script declaration");
        stmt=trim(stmt.substr(1,stmt.size()-2));
        Signature sig;
        sig.name=name; sig.result=type(ret);
        while(!stmt.empty()) {
            // Commas in a vector default are not argument delimiters.
            Size n=0; int nesting=0; bool literal=false;
            for(;n<stmt.size();++n) {
                if(stmt[n]=='"') literal=!literal;
                if(literal) continue;
                if(stmt[n]=='[') ++nesting;
                if(stmt[n]==']') --nesting;
                if(stmt[n]==',' && !nesting) break;
            }
            need(nesting==0 && sig.args.size()<255,"Invalid argument list");
            auto param=trim(stmt.substr(0,n));
            stmt=n==stmt.size()?Text{}:trim(stmt.substr(n+1));
            sig.args.push_back(type(word(param)));
            const auto eq=param.find('=');
            Text d=eq==Text::npos?Text{}:trim(param.substr(eq+1));
            auto c=constants.find(d);
            if(c!=constants.end()) d=c->second;
            need(d.size()<=1024,"Invalid script default value");
            sig.defaults.emplace_back(d);
        }
        functions.push_back(std::move(sig));
    }
    need(!functions.empty(),"No script commands found");
    return functions;
}

Value default_argument(K kind, Text text, Object self) {
    if(text.empty()) return Value::zero(kind);
    if(kind==K::Object) return Value::obj(text=="OBJECT_SELF"?self:invalid);
    if(kind==K::String && text.size()>=2 && text.front()=='"' && text.back()=='"')
        return Value::string(text.substr(1,text.size()-2));
    if(kind==K::Int) {
        if(text=="TRUE") return Value::integer(1);
        if(text=="FALSE") return Value::integer(0);
        I32 n=0;
        if(text.substr(0,2)=="0x") std::from_chars(text.data()+2,text.data()+text.size(),n,16);
        else std::from_chars(text.data(),text.data()+text.size(),n);
        return Value::integer(n);
    }
    if(kind==K::Float) {
        float n=0;
        std::from_chars(text.data(),text.data()+text.size(),n);
        return Value::real(n);
    }
    if(kind==K::Vector && text.front()=='[' && text.back()==']') {
        text.remove_prefix(1);
        std::array<float,3> v{};
        for(auto& n:v) {
            auto part=trim(text.substr(0,text.find_first_of(",]")));
            need(!part.empty(),"Malformed vector default");
            std::from_chars(part.data(),part.data()+part.size(),n);
            auto comma=text.find(',');
            if(comma!=Text::npos) text.remove_prefix(comma+1);
        }
        return Value::vector(v[0],v[1],v[2]);
    }
    return Value::zero(kind);
}

U16 u16(const Bytes& b, Size i) { return U16((U16(b[i])<<8) | b[i+1]); }
U32 u32(const Bytes& b, Size i) { return (U32(u16(b,i))<<16) | u16(b,i+2); }
I32 i32(const Bytes& b, Size i) { return static_cast<I32>(u32(b,i)); }
float f32(const Bytes& b, Size i) {
    auto bits = u32(b,i);
    static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559);
    float f;
    std::memcpy(&f,&bits,sizeof(f));
    return f;
}

enum Op : U8 {
    DownSP=1, Reserve, TopSP, Constant, Command,
    LogicalAnd, LogicalOr, InclusiveOr, ExclusiveOr, BitAnd,
    Equal, NotEqual, GreaterEqual, Greater, Less, LessEqual,
    ShiftLeft, ShiftRight, LongShift, Add, Subtract, Multiply, Divide, Remainder,
    Negate, Complement, MoveSP, StoreAll, Jump, CallSub, JumpZero, Return,
    Destruct, LogicalNot, DecSP, IncSP, JumpNonzero, DownBP, TopBP, DecBP, IncBP,
    SaveBP, RestoreBP, StoreState, Nop
};
constexpr U8 ii=32, ff=33, oo=34, ss=35, aggregate=36, intFloat=37, floatInt=38;
constexpr U8 vv=58, vf=59, fv=60;

bool is_branch(U8 op) {
    return op==Jump || op==CallSub || op==JumpZero || op==JumpNonzero;
}
bool is_copy(U8 op) { return op==DownSP || op==TopSP || op==DownBP || op==TopBP; }
bool is_update(U8 op) { return op==DecSP || op==IncSP || op==DecBP || op==IncBP; }
bool numeric(U8 q) { return q==ii || q==ff || q==intFloat || q==floatInt; }
Size words(U32 bytes) {
    need((bytes&3)==0 && bytes/4<=max_words,"Invalid word count");
    return bytes/4;
}

bool valid(U8 op, U8 q) {
    if(is_copy(op)||op==Destruct) return q==1;
    if(is_update(op)||op==LogicalNot||op==Complement) return q==3;
    if(op==Reserve) return (q>=3 && q<=6) || (q>=16 && q<=19);
    if(op==Constant) return q>=3 && q<=6;
    if(op==Negate) return q==3 || q==4;
    if((op>=LogicalAnd && op<=BitAnd) || (op>=ShiftLeft && op<=LongShift) || op==Remainder) return q==ii;
    if(op==Equal || op==NotEqual) return (q>=ii && q<=aggregate) || (q>=48 && q<=51);
    if(op>=GreaterEqual && op<=LessEqual) return q==ii || q==ff;
    if(op==Add || op==Subtract) return numeric(q) || q==vv || (op==Add && q==ss);
    if(op==Multiply || op==Divide) return numeric(q) || q==vf || (op==Multiply && q==fv);
    if(op==StoreState || op==StoreAll) return q>0;
    return (is_branch(op)||op==Command||op==MoveSP||op==Return||op==SaveBP||op==RestoreBP||op==Nop) && q==0;
}

// Check every instruction and jump before the first host side effect. A branch
// is never allowed into a string, immediate operand or file header.
Size next(const Bytes& b, Size pc) {
    const auto op=b[pc], q=b[pc+1];
    if(op==Constant) return pc+(q==5?4+u16(b,pc+2):6);
    if(op==Command) return pc+5;
    if(op==StoreState) return pc+10;
    if(is_copy(op) || op==Destruct) return pc+8;
    if(is_branch(op) || is_update(op) || op==MoveSP) return pc+6;
    if((op==Equal || op==NotEqual) && q==aggregate) return pc+4;
    return pc+2;
}

Size target(const Bytes& b, Size pc) {
    const std::int64_t delta=is_branch(b[pc])?i32(b,pc+2):b[pc+1];
    const std::int64_t position=static_cast<std::int64_t>(pc)+delta;
    need(position>=static_cast<std::int64_t>(code_start) && position<static_cast<std::int64_t>(b.size()),
         "NCS jump outside code");
    return static_cast<Size>(position);
}

void validate(const Bytes& b,const Actions& actions,Inspection* info) {
    need(b.size()>=code_start+2 && b.size()<=max_program && !std::memcmp(b.data(),"NCS V1.0B",9) &&
         u32(b,9)==b.size(),"Invalid NCS V1.0 program");
    std::vector<bool> boundaries(b.size());
    for(Size pc=code_start;pc<b.size();) {
        boundaries[pc]=true;
        need(b.size()-pc>=2,"Truncated NCS opcode");
        const auto op=b[pc], q=b[pc+1];
        if(!valid(op,q)) throw Error("Invalid NCS opcode or qualifier at "+std::to_string(pc));
        if(op==Constant && q==5) need(b.size()-pc>=4,"Truncated NCS string size");
        const Size end=next(b,pc);
        need(end<=b.size(),"Truncated NCS instruction");
        if(op==Command) {
            const U16 id=u16(b,pc+2);
            actions.at(id);
            if(info) info->calls.push_back(id);
        } else if(is_copy(op)||is_update(op)||op==MoveSP) {
            need((u32(b,pc+2)&3)==0,"Unaligned NCS stack address");
            if(is_copy(op)) words(u16(b,pc+6));
        } else if(op==Destruct) {
            need(words(u16(b,pc+4))+words(u16(b,pc+6))<=words(u16(b,pc+2)),"Invalid NCS struct range");
        } else if(op==StoreState) {
            words(u32(b,pc+2)); words(u32(b,pc+6));
        } else if((op==Equal || op==NotEqual) && q==aggregate) {
            words(u16(b,pc+2));
        }
        if(info) ++info->instructions;
        pc=end;
    }
    for(Size pc=code_start;pc<b.size();pc=next(b,pc)) {
        if(is_branch(b[pc]) || b[pc]==StoreState || b[pc]==StoreAll)
            need(boundaries[target(b,pc)],"NCS jump into operand bytes");
    }
}
} // namespace

Actions::Actions(const Resources& db) {
    auto data=db.read("nwscript",2009);
    need(!data.empty(),"Missing NWScript declarations");
    functions_=declarations(Text(reinterpret_cast<const char*>(data.data()),data.size()));
    need(size()==772 && at(0).name=="Random" && at(204).name=="ActionStartConversation" &&
         at(548).name=="GetFirstPC","Expected KOTOR I PC command table");
}
Actions::Actions(Text data) : functions_(declarations(data)) {}
const Signature& Actions::at(Size id) const {
    if(id>=functions_.size()) throw Error("Unknown script command "+std::to_string(id));
    return functions_[id];
}
int Actions::find(Text name) const noexcept {
    for(Size i=0;i<size();++i) if(functions_[i].name==name) return static_cast<int>(i);
    return -1;
}

struct Saved {
    std::shared_ptr<const Bytes> code;
    Size pc=0, base=0;
    std::vector<Value> stack;
};

const std::vector<Value>& captured(const Continuation& saved) {
    static const std::vector<Value> empty;
    return saved?saved->stack:empty;
}

namespace {
bool same_string(Text a,Text b) {
    // PC scripts compare tags with constants of different capitalization.
    // Fold ASCII for equality only, preserving the bytes for display/slicing.
    auto lower=[](char ch){return ch>='A'&&ch<='Z'?ch-'A'+'a':int(ch);};
    return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),
        [&](char l,char r){return lower(l)==lower(r);});
}
bool same(const Value& a,const Value& b) {
    if(a.kind!=b.kind) return false;
    switch(a.kind) {
        case K::Int: return a.i==b.i;
        case K::Float: return a.f==b.f;
        case K::String: return same_string(a.s,b.s);
        default: return a.object==b.object;
    }
}

template<class T> bool compare(U8 op,T a,T b) {
    switch(op) {
        case Greater: return a>b;
        case GreaterEqual: return a>=b;
        case Less: return a<b;
        case LessEqual: return a<=b;
        default: throw Error("Invalid ordering operator");
    }
}

I32 integral(U8 op,I32 a,I32 b) {
    const U32 x=static_cast<U32>(a), y=static_cast<U32>(b);
    switch(op) {
        case LogicalAnd: return a && b;
        case LogicalOr: return a || b;
        case InclusiveOr: return a|b;
        case ExclusiveOr: return a^b;
        case BitAnd: return a&b;
        case ShiftLeft: return static_cast<I32>(x<<(y&31));
        case ShiftRight:
            // Odyssey's signed shift truncates negative results toward zero.
            return a>=0 ? a>>(y&31) : static_cast<I32>(0u-((0u-x)>>(y&31)));
        case LongShift: return a>>(y&31);
        case Add: return static_cast<I32>(x+y);
        case Subtract: return static_cast<I32>(x-y);
        case Multiply: return static_cast<I32>(x*y);
        case Divide: case Remainder:
            need(b!=0,"Integer division by zero");
            need(a!=std::numeric_limits<I32>::min() || b!=-1,"Integer division overflow");
            return op==Divide ? a/b : a%b;
        default: return compare(op,a,b);
    }
}
float decimal(U8 op,float a,float b) {
    switch(op) {
        case Add: return a+b;
        case Subtract: return a-b;
        case Multiply: return a*b;
        case Divide: need(b!=0,"Float division by zero"); return a/b;
        default: throw Error("Invalid float arithmetic operator");
    }
}

struct Runner {
    const Actions& actions;
    Object self;
    const Handler& handler;
    const Options& options;
    const Bytes& bytes;
    std::shared_ptr<const Bytes> code;
    std::vector<Value> stack;
    std::vector<Size> returns, frames;
    Size pc=code_start, base=0, storage=0;
    Continuation pending;
    bool closure=false;
    Runner(const Actions& table,Object owner,const Handler& host,const Options& limits,const Bytes& source)
        : actions(table), self(owner), handler(host), options(limits), bytes(source) {}

    void account(const Value& value) {
        need(value.s.size()<=max_string && storage<=max_string_storage-value.s.size(),
             "String memory limit reached");
        storage+=value.s.size();
    }
    void push(Value value) {
        need(stack.size()<options.max_stack && stack.size()<max_words,"Script stack overflow");
        if(value.kind==K::Vector) {
            push(Value::real(value.v.x));
            push(Value::real(value.v.y));
            push(Value::real(value.v.z));
        } else {
            account(value);
            stack.emplace_back(std::move(value));
        }
    }
    void trim_to(Size size) {
        need(size<=stack.size(),"Script stack underflow");
        while(stack.size()>size) {
            storage-=stack.back().s.size();
            stack.pop_back();
        }
    }
    Value pop(K kind) {
        if(kind==K::Vector) {
            float z=pop(K::Float).f;
            float y=pop(K::Float).f;
            return Value::vector(pop(K::Float).f,y,z);
        }
        need(!stack.empty(),"Script stack underflow");
        if(stack.back().kind!=kind)
            throw Error("Expected value type "+std::to_string(static_cast<int>(kind))+
                        ", got "+std::to_string(static_cast<int>(stack.back().kind)));
        storage-=stack.back().s.size();
        auto v=std::move(stack.back());
        stack.pop_back();
        return v;
    }
    Size relative(Size origin,I32 delta,Size n=1) const {
        const auto at=static_cast<std::int64_t>(origin)+delta/4;
        need(at>=0 && static_cast<Size>(at)<=stack.size() && n<=stack.size()-static_cast<Size>(at),
             "Script stack address outside frame");
        return static_cast<Size>(at);
    }

    void copy(U8 op,Size pos) {
        const auto count=words(u16(bytes,pos+6));
        const auto origin=(op==DownBP || op==TopBP) ? base : stack.size();
        const auto offset=relative(origin,i32(bytes,pos+2),count);
        if(op==TopSP || op==TopBP) {
            // Pass by value before any vector growth can invalidate references.
            for(Size k=0;k<count;++k) push(stack[offset+k]);
        } else {
            const auto from=stack.size()-count;
            need(offset<=from,"Invalid script copy direction");
            for(Size k=0;k<count;++k) {
                auto& dest=stack[offset+k];
                storage-=dest.s.size();
                dest=stack[from+k];
                account(dest);
            }
        }
    }
    void remove_struct(Size pos) {
        const auto total=words(u16(bytes,pos+2));
        const auto offset=words(u16(bytes,pos+4));
        const auto keep=words(u16(bytes,pos+6));
        need(total<=stack.size(),"Script destruct outside frame");
        const Size from=stack.size()-total;
        if(offset) {
            for(Size k=0;k<keep;++k) {
                auto& dest=stack[from+k];
                auto& src=stack[from+offset+k];
                storage-=dest.s.size()+src.s.size();
                dest=std::move(src);
                account(dest); account(src);
            }
        }
        trim_to(from+keep);
    }
    void save(Size pos, bool all) {
        need(base<=stack.size(),"Invalid base pointer in closure");
        const Size globals=all?base:words(u32(bytes,pos+2));
        const Size locals=all?stack.size()-base:words(u32(bytes,pos+6));
        need(globals<=base && locals<=stack.size()-base,"Invalid captured script frame");
        auto saved=std::make_shared<Saved>();
        saved->code=code;
        saved->pc=target(bytes,pos);
        saved->base=globals;
        saved->stack.reserve(globals+locals);
        for(Size i=base-globals;i<base;++i) saved->stack.push_back(stack[i]);
        for(Size i=stack.size()-locals;i<stack.size();++i) saved->stack.push_back(stack[i]);
        pending=std::move(saved);
    }
    void load(const Saved& saved) {
        closure=true;
        code=saved.code;
        pc=saved.pc;
        base=saved.base;
        for(const auto& v:saved.stack) push(v);
    }
    void constant(U8 q,Size pos) {
        switch(static_cast<K>(q)) {
            case K::Int: push(Value::integer(i32(bytes,pos+2))); break;
            case K::Float: push(Value::real(f32(bytes,pos+2))); break;
            case K::String: push(Value::string(Text(reinterpret_cast<const char*>(bytes.data()+pos+4),u16(bytes,pos+2)))); break;
            case K::Object: {
                const U32 id=u32(bytes,pos+2);
                need(!id || id==1 || id==0xffffffffu || id==0x7f000000u,"Bad script object constant");
                push(Value::obj(id?invalid:self));
                break;
            }
            default: throw Error("Invalid constant type");
        }
    }
    void command(Size pos) {
        Call c;
        c.pc=pos;
        c.id=u16(bytes,pos+2);
        c.self=self;
        c.supplied=bytes[pos+4];
        const auto& fn=actions.at(c.id);
        c.name=fn.name; c.result=fn.result;
        c.args.reserve(std::max(c.supplied,fn.args.size()));
        try {
            if(fn.name=="AddPartyMember" && c.supplied==1 &&
               !stack.empty() && stack.back().kind==K::Object) {
                // Old single-object form leaves selection of the NPC slot to
                // the engine. Keep the object in the current second parameter.
                c.args.push_back(Value::integer(-1));
                c.args.push_back(pop(K::Object));
            }
            for(Size i=c.args.size();i<c.supplied;++i) {
                // A few older retail scripts were compiled with an extra
                // parameter. Preserve that stack word instead of dropping it.
                if(i>=fn.args.size()) {
                    need(!stack.empty(),"Missing legacy command argument");
                    c.args.push_back(pop(stack.back().kind));
                } else if(fn.args[i]==K::Action) {
                    need(bool(pending),"Missing captured command");
                    c.action=std::move(pending);
                    c.args.push_back(Value::zero(K::Action));
                } else if(fn.name=="ActionBarkString" && c.supplied==2 && i==0 &&
                          !stack.empty() && stack.back().kind==K::Object) {
                    // Legacy (speaker, stringRef). Hand the host the modern
                    // argument order with the speaker retained as an extra.
                    auto speaker=pop(K::Object);
                    c.args.push_back(pop(K::Int));
                    c.args.push_back(std::move(speaker));
                    break;
                } else c.args.push_back(pop(fn.args[i]));
            }
            for(Size i=c.args.size();i<fn.args.size();++i)
                c.args.push_back(default_argument(fn.args[i],fn.defaults[i],self));
            need(bool(handler),"No script command handler");
            auto result=handler(c);
            if(fn.result!=K::Void) {
                need(result.kind==fn.result,"Incorrect host result type");
                push(std::move(result));
            }
        } catch(const Error& e) {
            throw Error(fn.name+": "+e.what());
        }
    }
    void equal(U8 q,bool negate,Size pos) {
        bool match=true;
        if(q==aggregate) {
            Size n=words(u16(bytes,pos+2));
            need(n<=stack.size()/2,"Struct comparison outside stack");
            const Size start=stack.size()-2*n;
            for(Size j=0;j<n;++j)
                if(!same(stack[start+j],stack[start+n+j])) match=false;
            trim_to(start);
        } else {
            K k=q==ii?K::Int:q==ff?K::Float:q==oo?K::Object:q==ss?K::String:static_cast<K>(q-32);
            auto b=pop(k);
            auto a=pop(k);
            match=same(a,b);
        }
        push(Value::integer(match!=negate));
    }
    void binary(U8 op,U8 q,Size pos) {
        if(op==Equal || op==NotEqual) {equal(q,op==NotEqual,pos);return;}
        if(q==ii) {
            I32 b=pop(K::Int).i;
            I32 a=pop(K::Int).i;
            push(Value::integer(integral(op,a,b)));
        } else if(q==ss) {
            auto b=pop(K::String);
            auto a=pop(K::String);
            need(a.s.size()+b.s.size()<=max_string,"String overflow");
            a.s+=b.s;
            push(std::move(a));
        } else if(q==vv || q==vf || q==fv) {
            auto xyz=[this](bool scalar){
                if(!scalar) return pop(K::Vector).v;
                const auto f=pop(K::Float).f;
                return Vector{f,f,f};
            };
            auto b=xyz(q==vf);
            auto a=xyz(q==fv);
            push(Value::vector(decimal(op,a.x,b.x),decimal(op,a.y,b.y),decimal(op,a.z,b.z)));
        } else {
            const float b=q==floatInt?static_cast<float>(pop(K::Int).i):pop(K::Float).f;
            const float a=q==intFloat?static_cast<float>(pop(K::Int).i):pop(K::Float).f;
            if(op>=GreaterEqual && op<=LessEqual) push(Value::integer(compare(op,a,b)));
            else push(Value::real(decimal(op,a,b)));
        }
    }
    Result execute() {
        Size pos=pc;
        try {
            for(Size steps=0;steps<options.max_steps;++steps) {
                pos=pc;
                need(pc<bytes.size(),"Script ended without return");
                const auto op=bytes[pos], q=bytes[pos+1];
                if(options.trace) options.trace({pc,stack.size(),base,returns.size(),op,q});
                pc=next(bytes,pos);
                if(is_copy(op)) copy(op,pos);
                else if(op>=LogicalAnd && op<=Remainder) binary(op,q,pos);
                else if(is_update(op)) {
                    const Size origin=(op==DecBP || op==IncBP)?base:stack.size();
                    auto& v=stack[relative(origin,i32(bytes,pos+2))];
                    need(v.kind==K::Int,"Increment of non-integer");
                    v.i=integral(op==IncBP||op==IncSP?Add:Subtract,v.i,1);
                } else switch(op) {
                    case Reserve: push(Value::zero(static_cast<K>(q))); break;
                    case Constant: constant(q,pos); break;
                    case Command: command(pos); break;
                    case Negate:
                        if(q==3) push(Value::integer(integral(Subtract,0,pop(K::Int).i)));
                        else push(Value::real(-pop(K::Float).f));
                        break;
                    case LogicalNot: push(Value::integer(!pop(K::Int).i)); break;
                    case Complement: push(Value::integer(~pop(K::Int).i)); break;
                    case MoveSP: trim_to(relative(stack.size(),i32(bytes,pos+2),0)); break;
                    case Jump: pc=target(bytes,pos); break;
                    case JumpZero: case JumpNonzero:
                        if((pop(K::Int).i==0)==(op==JumpZero)) pc=target(bytes,pos);
                        break;
                    case CallSub:
                        need(returns.size()<options.max_depth && returns.size()<max_words,"Subroutine limit reached");
                        returns.push_back(pc);
                        pc=target(bytes,pos);
                        break;
                    case Return:
                        if(returns.empty())
                            return {closure || stack.empty()?Value{}:std::move(stack.back()),steps+1};
                        pc=returns.back();
                        returns.pop_back();
                        break;
                    case Destruct: remove_struct(pos); break;
                    case SaveBP: {
                        // Relative global offsets exclude the saved pointer cell.
                        const auto before=stack.size();
                        push(Value::integer(static_cast<I32>(base*4)));
                        frames.push_back(base);
                        base=before;
                        break;
                    }
                    case RestoreBP:
                        // Some PC switch arms jump past a local's MOVSP on
                        // break. Unwind to the recorded frame cell, never
                        // interpret a leftover event number as a pointer.
                        need(!frames.empty() && base<stack.size(),"Missing saved base pointer");
                        trim_to(base+1);
                        base=words(static_cast<U32>(pop(K::Int).i));
                        need(base==frames.back() && base<=stack.size(),"Invalid restored base pointer");
                        frames.pop_back();
                        break;
                    case StoreState: case StoreAll: save(pos,op==StoreAll); break;
                    case Nop: break;
                    default: throw Error("Unknown script opcode");
                }
            }
            throw Error("Instruction limit reached");
        } catch(const Error& e) {
            throw Error("NCS at byte "+std::to_string(pos)+": "+e.what());
        }
    }
};
} // namespace

Inspection VM::inspect(const Bytes& b) const {
    Inspection info;
    validate(b,actions_,&info);
    return info;
}

Result VM::run(const Bytes& b,Object self,const Handler& handler,const Options& options) const {
    validate(b,actions_,nullptr);
    return execute(std::make_shared<const Bytes>(b),self,handler,options);
}

Result VM::run_cached(Bytes b,Object self,const Handler& handler,const Options& options) {
    // Heartbeats and perception handlers often execute the same large program.
    // Size is only an index. Compare every byte before reusing the validated
    // copy, including when a different module overrides a script of that size.
    const Size length=b.size();
    const auto found=programs_.find(length);
    if(action_count_==actions_.size()&&found!=programs_.end()&&*found->second==b)
        return execute(found->second,self,handler,options);
    validate(b,actions_,nullptr);
    auto program=std::make_shared<const Bytes>(std::move(b));
    if(action_count_!=actions_.size()||programs_.size()>=256||length>max_program-program_bytes_){
        programs_.clear();
        program_bytes_=0;action_count_=actions_.size();
    }
    if(programs_.insert_or_assign(length,program).second)program_bytes_+=length;
    return execute(std::move(program),self,handler,options);
}

Result VM::execute(std::shared_ptr<const Bytes> program,Object self,const Handler& handler,const Options& options) const {
    // Executing a command can unload the module that owns the source bytes.
    Runner runner(actions_,self,handler,options,*program);
    runner.code=std::move(program);
    return runner.execute();
}

Result VM::resume(const Continuation& saved,Object self,const Handler& handler,const Options& options) const {
    need(bool(saved),"Cannot resume a null action");
    Runner runner(actions_,self,handler,options,*saved->code);
    runner.load(*saved);
    return runner.execute();
}

Bytes serialize(const Continuation& saved) {
    if(!saved)return {};
    Bytes out={'N','C','A',1};
    auto number=[&](U32 n){
        for(int shift=24;shift>=0;shift-=8)out.push_back(static_cast<U8>(n>>shift));
    };
    number(static_cast<U32>(saved->code->size()));
    number(static_cast<U32>(saved->pc));
    number(static_cast<U32>(saved->base));
    number(static_cast<U32>(saved->stack.size()));
    out.insert(out.end(),saved->code->begin(),saved->code->end());
    for(const auto& v:saved->stack) {
        out.push_back(static_cast<U8>(v.kind));
        if(v.kind==K::String) {
            number(static_cast<U32>(v.s.size()));
            out.insert(out.end(),v.s.begin(),v.s.end());
        } else if(v.kind==K::Int)number(static_cast<U32>(v.i));
        else if(v.kind==K::Float) {
            U32 bits;
            std::memcpy(&bits,&v.f,4);
            number(bits);
        } else number(v.object);
    }
    return out;
}

Continuation deserialize(const Bytes& b,const Actions& actions) {
    if(b.empty())return {};
    need(b.size()>=20 && b.size()<=max_program+max_string_storage+20+5*max_words &&
        !std::memcmp(b.data(),"NCA\1",4),"Bad stored action header");
    Size size=u32(b,4), pc=u32(b,8), base=u32(b,12), count=u32(b,16);
    need(size<=max_program && size<=b.size()-20 && count<=max_words && base<=count &&
        count<=(b.size()-20-size)/5,"Invalid stored action bounds");
    auto saved=std::make_shared<Saved>();
    saved->pc=pc;
    saved->base=base;
    saved->code=std::make_shared<const Bytes>(b.begin()+20,b.begin()+20+size);
    const auto& code=*saved->code;
    validate(code,actions,nullptr);
    bool found=false;
    for(Size i=code_start;i<size;i=next(code,i)) {
        if((code[i]==StoreState || code[i]==StoreAll) && target(code,i)==pc &&
           (code[i]==StoreAll || (words(u32(code,i+2))==base && words(u32(code,i+6))==count-base))) {
            found=true;
            break;
        }
    }
    need(found,"Stored action has no matching capture site");
    Size at=20+size,storage=0;
    saved->stack.reserve(count);
    for(Size j=0;j<count;++j) {
        need(b.size()-at>=5,"Truncated stored action");
        auto kind=b[at++];
        need(valid(Reserve,kind),"Invalid stored value type");
        auto k=static_cast<K>(kind);
        auto n=u32(b,at);at+=4;
        if(k==K::String) {
            need(n<=max_string && n<=b.size()-at && n<=max_string_storage-storage,"Invalid stored string");
            storage+=n;
            saved->stack.push_back(Value::string(Text(reinterpret_cast<const char*>(b.data()+at),n)));
            at+=n;
        } else if(k==K::Int)saved->stack.push_back(Value::integer(static_cast<I32>(n)));
        else if(k==K::Float)saved->stack.push_back(Value::real(f32(b,at-4)));
        else saved->stack.push_back(Value::handle(k,n));
    }
    need(at==b.size(),"Trailing stored action data");
    return saved;
}
} // namespace k1::ncs
