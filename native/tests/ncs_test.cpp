// SPDX-License-Identifier: GPL-3.0-or-later
#include "ncs.hpp"
#include "resources.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <utility>

namespace {
using namespace k1::ncs;
using U32=std::uint32_t;
using U8=std::uint8_t;
namespace fs=std::filesystem;

void check(bool ok,const char* error) {
    if(!ok) throw std::runtime_error(error);
}
template<typename F> void reject(F fn) {
    try {fn();} catch(const Error&) {return;}
    throw std::runtime_error("Invalid script accepted");
}

void put(Bytes& b,std::size_t i,U32 n) {
    for(unsigned j=0;j<4;++j) b.at(i+j)=U8(n>>(24-j*8));
}
Bytes program(std::initializer_list<U8> code) {
    Bytes out={'N','C','S',' ','V','1','.','0','B',0,0,0,0};
    out.insert(out.end(),code);
    put(out,9,static_cast<U32>(out.size()));
    return out;
}

void synthetic() {
    const Actions actions(
        "int OPT = -1; /* ignored */ int Increase(int value); // test\n"
        "void Wait(float delay, action task); void Notify(object owner,string text,int n);"
        "vector Scale(vector xyz,float scale); int Flag(int n=OPT);"
        "void Assign(object owner,action task);");
    check(actions.size()==6 && actions.find("Flag")==4 && actions.find("Absent")==-1,"Action table");
    const VM vm(actions);
    const auto plain=program({
        2,3,                   // return slot
        30,0,0,0,0,8, 32,0,   // JSR to body and RETN
        4,3,0,0,0,9, 4,3,0,0,0,4, 21,32,
        5,0,0,0,1, 1,1,255,255,255,248,0,4,
        27,0,255,255,255,252, 32,0
    });
    std::size_t traces=0;
    Options opt;
    opt.trace=[&](const Trace& t) {
        check(t.pc>=13 && t.pc<plain.size(),"Trace address");
        ++traces;
    };
    auto inc=[](const Call& c) {
        check(c.self==42 && c.name=="Increase" && c.supplied==1,"Function dispatch");
        return Value::integer(c.args.at(0).i+1);
    };
    auto r=vm.run(plain,42,inc,opt);
    check(r.value.i==6 && r.steps==traces && traces==10,"Subroutine and stack copies");
    auto info=vm.inspect(plain);
    check(info.instructions==10 && info.calls.size()==1 && info.calls[0]==0,"Script inspection");

    // Capture a global string plus a local integer, mutate the originals,
    // and resume twice with different owners after the source no longer exists.
    Continuation task;
    {
        auto suspend=program({
            4,5,0,2,'o','k', 42,0, 4,3,0,0,0,8,
            44,16,0,0,0,4,0,0,0,4, 29,0,0,0,0,35,
            3,1,255,255,255,252,0,4,
            39,1,255,255,255,252,0,4, 4,6,0,0,0,0, 5,0,0,2,3, 32,0,
            4,4,63,128,0,0, 5,0,0,1,2,
            36,3,255,255,255,252,
            4,5,0,1,'X', 38,1,255,255,255,252,0,4,
            27,0,255,255,255,248, 43,0, 27,0,255,255,255,252, 32,0
        });
        vm.run(suspend,1,[&](const Call& c){
            check(c.name=="Wait" && c.args.at(0).f==1 && c.action,"Capture arguments");
            task=c.action;
            return Value{};
        });
    }
    for(Object owner:{5u,88u}) {
        int calls=0;
        auto rr=vm.resume(task,owner,[&](const Call& c) {
            check(c.self==owner && c.name=="Notify" && c.args.at(0).object==owner &&
                  c.args.at(1).s=="ok" && c.args.at(2).i==8,"Saved frame or self");
            ++calls;
            return Value{};
        });
        check(calls==1 && rr.value.kind==Kind::Void,"Closure returned captured data");
    }
    auto vec=program({
        4,4,64,0,0,0, 4,4,63,128,0,0, 4,4,64,0,0,0, 4,4,64,64,0,0,
        5,0,0,3,2, 33,1,0,12,0,8,0,4, 32,0
    });
    auto z=vm.run(vec,1,[](const Call& c){
        auto xyz=c.args.at(0).v;
        float f=c.args.at(1).f;
        check(xyz.x==1 && xyz.y==2 && xyz.z==3 && f==2,"Vector order");
        return Value::vector(xyz.x*f,xyz.y*f,xyz.z*f);
    });
    check(z.value.f==6,"Vector component selection");
    auto fallback=vm.run(program({5,0,0,4,0,32,0}),1,[](const Call& c){return c.args.at(0);});
    check(fallback.value.i==-1,"Missing optional parameter");
    auto math=[&](std::initializer_list<U8> instructions) { return vm.run(program(instructions),1,{}).value; };
    check(math({4,3,127,255,255,255,36,3,255,255,255,252,32,0}).i==
          std::numeric_limits<std::int32_t>::min(),"Signed wrap at 32 bits");
    check(math({4,3,0,0,0,9,4,3,0,0,0,2,23,32,32,0}).i==4,"Integer division");
    check(math({4,3,0,0,0,1,4,4,63,0,0,0,20,37,32,0}).f==1.5f,"Mixed addition");
    check(math({4,5,0,1,'x',4,5,0,2,'y','z',20,35,32,0}).s=="xyz","String addition");
    check(math({4,3,0,0,0,2,4,3,0,0,0,2,11,36,0,4,32,0}).i==1,"Struct equality");
    check(math({4,3,0,0,0,0,31,0,0,0,0,12,4,3,0,0,0,7,4,3,0,0,0,3,32,0}).i==3,
          "Conditional branch");
    // Reject malformed input before any host calls and put hard limits on loops.
    for(std::size_t i=0;i<plain.size();++i) {
        auto truncated=plain;
        truncated.resize(i);
        reject([&]{vm.run(truncated,42,inc);});
    }
    reject([&]{vm.resume({},1,{});});
    reject([&]{math({3,1,255,255,255,252,0,4,32,0});});
    reject([&]{math({4,5,1,1,3,5,32,0});});
    reject([&]{math({1,1,255,255,255,255,0,4,32,0});});
    reject([&]{math({4,3,0,0,0,5,4,3,0,0,0,0,23,32,32,0});});
    reject([&]{math({4,3,128,0,0,0,4,3,255,255,255,255,23,32,32,0});});
    reject([&]{math({4,3,0,0,0,0,34,4,32,0});});
    reject([&]{math({4,3,0,0,0,0,21,32,32,0});});
    reject([&]{math({44,16,0,0,0,4,0,0,0,0,29,0,0,0,0,8,32,0,32,0});});
    reject([&]{math({5,0,0,99,0,32,0});});
    reject([&]{math({29,0,255,255,255,255,32,0});});
    reject([&]{math({33,1,0,8,0,4,0,8,32,0});});
    int touched=0;
    reject([&]{vm.run(program({5,0,0,4,0,29,0,0,0,0,1,32,0}),1,
        [&](const Call&){++touched;return Value::integer(0);});});
    check(!touched,"Branch into operand ran code");
    Options limits;
    limits.max_steps=30; limits.max_depth=4; limits.max_stack=6;
    reject([&]{vm.run(program({29,0,0,0,0,0}),1,{},limits);});
    reject([&]{vm.run(program({30,0,0,0,0,0}),1,{},limits);});
    reject([&]{vm.run(program({2,3,29,0,255,255,255,254}),1,{},limits);});
}
} // namespace

void test_ncs() { synthetic(); }


namespace {
Bytes file_bytes(const fs::path& path) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    const auto size=std::streamoff(f.tellg());
    check(size>=20 && size<=32*1024*1024,"Script archive size");
    Bytes bytes(static_cast<std::size_t>(size));
    f.seekg(0);
    check(bool(f.read(reinterpret_cast<char*>(bytes.data()),size)),"Script archive read");
    return bytes;
}

U32 le(const Bytes& b,std::size_t pos) {
    U32 n=0;
    for(unsigned i=0;i<4;++i) n|=U32(b.at(pos+i))<<(8*i);
    return n;
}

void opening(const VM& vm,const Bytes& script) {
    // The first area composes DelayCommand and AssignCommand. Confirm that
    // closure capture survives the outer return and the assigned owner changes.
    Continuation delayed,assigned;
    Object subject=0;
    bool movie=false, conversation=false;
    int grants=0;
    auto host=[&](const Call& c) {
        if(c.name=="GetEnteringObject" || c.name=="GetFirstPC") return Value::obj(10);
        if(c.name=="GetIsPC" || c.name=="GetIsObjectValid") return Value::integer(1);
        if(c.name=="GetObjectByTag") {
            check(!c.args.at(0).s.empty(),"Actor lookup from captured globals");
            return Value::obj(90);
        }
        if(c.name=="CreateItemOnObject") ++grants;
        if(c.name=="PlayMovie") movie=!c.args.at(0).s.empty();
        if(c.name=="DelayCommand") {
            check(c.args.at(0).f>0 && c.self==2,"Initial delay");
            delayed=c.action;
        }
        if(c.name=="AssignCommand") {
            check(c.self==2,"Outer script owner");
            subject=c.args.at(0).object;
            assigned=c.action;
        }
        if(c.name=="ActionStartConversation") {
            check(c.self==90 && c.args.at(0).object==10 && !c.args.at(1).s.empty(),"Assigned dialog arguments");
            conversation=true;
        }
        return Value::zero(c.result);
    };
    vm.run(script,2,host);
    check(movie && grants>0 && delayed && !assigned && !conversation,"Area entry sequence");
    vm.resume(delayed,2,host);
    check(subject==90 && assigned && !conversation,"Delayed action");
    vm.resume(assigned,subject,host);
    check(conversation,"Assigned dialog");
}
} // namespace

// Private GOG 1.03 corpus. Probe each entry and the closures it actually
// schedules with typed neutral responses. This is an interpreter exercise.
// The host stub neither verifies the world nor covers every branch.
void test_ncs_pc(const std::filesystem::path& root) {
    k1::Resources db(root);
    Actions actions(db);
    check(actions.size()==772 && actions.at(128).args.size()==6 && actions.at(204).args.size()==12,
          "PC command declarations");
    VM vm(actions);
    std::size_t scripts=0,ops=0,commands=0,closures=0,steps=0,deferred=0;
    std::set<std::uint16_t> ids;
    bool entered=false;
    std::vector<fs::path> files{root/"data"/"scripts.bif"};
    for(const auto& item:fs::directory_iterator(root/"modules")) {
        auto ext=item.path().extension().string();
        if(ext==".rim" || ext==".RIM") files.push_back(item.path());
    }
    for(const auto& path:files) {
        const bool bif=path==files.front();
        auto b=file_bytes(path);
        check(!std::memcmp(b.data(),bif?"BIFFV1  ":"RIM V1.0",8),"Script archive header");
        const std::size_t count=le(b,bif?8:12), start=le(b,16), stride=bif?16:32;
        check(start<=b.size() && count<=(b.size()-start)/stride,"Script index range");
        for(std::size_t j=0;j<count;++j) {
            const auto index=start+j*stride;
            if(le(b,index+(bif?12:16))!=2010) continue;
            const std::size_t at=le(b,index+(bif?4:24)), size=le(b,index+(bif?8:28));
            check(at<=b.size() && size<=b.size()-at,"Script entry range");
            Bytes script(b.begin()+at,b.begin()+at+size);
            ++scripts;
            auto info=vm.inspect(script);
            ops+=info.instructions; commands+=info.calls.size();
            ids.insert(info.calls.begin(),info.calls.end());
            if(!bif && !std::memcmp(b.data()+index,"k_pend_area01",14)) {
                opening(vm,script);
                entered=true;
            }
            std::vector<Continuation> work;
            auto host=[&](const Call& c) {
                if(c.action) {
                    // Ambient loops intentionally enqueue their next cycle.
                    // A synthetic host has no clock or area lifetime to stop it.
                    if(work.size()<100) work.push_back(c.action);
                    else ++deferred;
                }
                if(c.name=="GetCurrentHitPoints" || c.name=="GetMaxHitPoints") return Value::integer(10);
                if(c.name=="IntToFloat") return Value::real(static_cast<float>(c.args.at(0).i));
                return Value::zero(c.result);
            };
            Options limits;
            limits.max_steps=5000;
            steps+=vm.run(script,99,host,limits).steps;
            for(std::size_t pos=0;pos<work.size();++pos) {
                auto action=work[pos];
                steps+=vm.resume(action,111,host,limits).steps;
                ++closures;
            }
        }
    }
    check(entered && scripts==12647 && ops==5668294 && commands==336059 && ids.size()==466 &&
          closures==11468 && steps==3868774,"PC script corpus totals");
    std::cout<<scripts<<" NCS files, "<<ops<<" instructions, "<<ids.size()<<" command IDs. "
             <<steps<<" steps and "<<closures<<" closures with a test host, "<<deferred<<" deferred.\n";
}
