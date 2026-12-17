// SPDX-License-Identifier: GPL-3.0-or-later
#include "StoryData.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
using namespace saga;
using std::string;

// Synthetic campaign. Each dialogue edge selects the first matching branch.
const string fixture=
    "K1S1\n"
    "O\ta0\ttrigger\tentry area\ttrigger1\tEntry\t\tguide\t\t-2.25\t3\t4.75\t0\t0\t1\t0\ttrigger_event\n"
    "P\ta0\t0\t0\t0\nP\ta0\t5\t0\t0\nP\ta0\t2\t3\t0\n"
    "O\ta1\tplaceable\tbox\tbox1\tLocker\tbox\t\t\t1\t2\t3\t1.57\t10\t4\t1\t\n"
    "I\ta1\ttool\t3\n"
    "T\ttool\tTool\n"
    "D\tguide\t0\tGuide\tvoice01\tbegin\tWelcome <FullName>!\n"
    "R\tguide\t0\t\t\tk_con_issoldier:1,k_con_isscout:2,*:3\tStart\n"
    "R\tguide\t0\tunshielded\t\tk_con_com42:3,*:2\tPay <CUSTOM42> repair part(s)\n"
    "R\tguide\t0\tunassigned\t\tk_con_com32:3,*:2\tPay <CUSTOM32> spike(s)\n"
    "R\tguide\t0\t\texit\tpatrol:1,*:-1\t\n"
    "D\tguide\t1\tGuide\t\t\tRoute A\n"
    "D\tguide\t2\tGuide\t\t\tRoute B\n"
    "D\tguide\t3\tGuide\t\t\tRoute C\n"
    "END\n";

GameFiles files(const string& bytes) {
    GameFiles fs;
    fs.files.push_back({"DaTa/CAMPAIGN.k1s",[bytes] {
        return std::make_unique<std::istringstream>(bytes);
    }});
    return fs;
}

template<class F> void rejects(F f) {
    bool threw=false;
    try {f();}catch(const std::runtime_error&) {threw=true;}
    assert(threw);
}
void invalid(const string& find,const string& replacement) {
    string data=fixture;
    data.replace(data.find(find),find.size(),replacement);
    rejects([&]{loadStoryData(files(data));});
}
}

int main() {
    assert(loadStoryData({}).objects.empty());
    auto data=loadStoryData(files(fixture));
    assert(data.objects.size()==2 && data.dialogues.size()==1);
    const auto& trigger=data.objects.at("a0");
    assert(trigger.polygon.size()==3 && trigger.pos.x==-2.25f && trigger.pos.z==4.75f);
    assert(trigger.script=="trigger_event" && trigger.tag=="entry area");
    assert(data.objects.at("a1").locked && data.objects.at("a1").loot.at("tool")==3);
    assert(data.items.at("tool")=="Tool");
    auto page=data.line("guide",0,"Scout",2,1,false,false,"Casey");
    assert(page.text=="Welcome Casey!" && page.voice=="voice01" && page.choices.size()==4);
    assert(page.choices.at(0).next==2 && page.choices.at(1).next==3 && page.choices.at(2).next==2);
    assert(page.choices.at(1).text=="Pay 2 repair parts" && page.choices.at(2).text=="Pay 2 spikes");
    assert(page.choices.back().next==-1 && page.choices.back().script=="exit");
    assert(page.choices.back().text=="Continue");
    page=data.line("guide",0,"soldier",1,2);
    assert(page.choices.at(0).next==1 && page.choices.at(1).next==2 && page.choices.at(2).next==3);
    page=data.line("guide",0,"scoundrel",0,0,true,true);
    assert(page.choices.size()==2 && page.choices.at(0).next==3 && page.choices.back().next==1);
    assert(data.line("guide",1).choices.empty());
    rejects([&]{data.line("guide",9);});
    rejects([&]{data.line("missing",0);});

    auto duplicates=files(fixture);
    duplicates.files.push_back(duplicates.files.front());
    rejects([&]{loadStoryData(duplicates);});
    invalid("K1S1","K1S0");
    invalid("END\n","");
    invalid("END\n","END\nextra\n");
    invalid("Tool",string(5000,'a'));
    invalid("voice01","../bad");
    invalid("a1\tplaceable","a0\tplaceable");
    invalid("T\ttool","T\tother");
    invalid("I\ta1","I\tbogus");
    invalid("I\ta1\ttool\t3","I\ta1\ttool\t-1");
    invalid("P\ta0","P\tab");
    invalid("-2.25","nan");
    invalid("-2.25","1e999");
    invalid("k_con_issoldier:1","k_con_issoldier:43");
    invalid("k_con_isscout","unknown");
    invalid("patrol:1,*:-1","patrol:1");
    invalid("patrol:1,*:-1","*:1,*:-1");
    invalid("Route A",string(1,'\0'));
    std::cout<<"Story data and branching tests passed\n";
}
