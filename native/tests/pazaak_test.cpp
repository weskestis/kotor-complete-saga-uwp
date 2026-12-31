// SPDX-License-Identifier: GPL-3.0-or-later
#include "pazaak.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <stdexcept>

namespace {
void check(bool valid) {
    if(!valid)throw std::runtime_error("Pazaak simulation mismatch");
}
}
void test_pazaak() {
    using namespace k1;
    std::mt19937 rng(1000);
    PazaakMatch::Deck deck{};
    for(int i=0;i<10;++i)deck[i]={i/2+1,false};
    PazaakMatch m;
    m.deal(rng,deck,deck);
    check(m.player.remaining()==4 && m.opponent.remaining()==4 && m.player.board.size()==1);
    m.player.board={9,10,4};
    m.player.hand[0]={3,true};
    check(m.play(0,true) && m.player.total()==20 && !m.play(1));
    m.opponent.board={10,10};
    m.opponent.stood=true;
    check(m.turn(true) && m.result==PazaakMatch::Outcome::Tie);
    check(!m.turn(true) && !m.play(1) && m.next_set(rng));
    check(m.player.remaining()==3 && !m.next_set(rng));
    m.player.board={10,10,1};
    check(m.turn(false) && m.opponent.wins==1);
    check(m.next_set(rng));
    m.player.board={1,1,1,1,2,2,2,2};
    check(m.play(1) && m.player.stood && m.turn(true));
    for(int round=0;round<250;++round) {
        m.deal(rng,deck,deck);
        int turns=0;
        while(!m.finished()) {
            if(m.result!=PazaakMatch::Outcome::Playing)check(m.next_set(rng));
            if(m.player.total()<20)for(int i=0;i<4;++i) {
                if(m.player.hand[i].value+m.player.total()==20) {check(m.play(i));break;}
            }
            check(m.turn(m.player.total()>=17));
            check(m.player.board.size()<=9 && m.opponent.board.size()<=9 && ++turns<200);
        }
        check(!m.next_set(rng) && (m.player.wins==3 || m.opponent.wins==3));
    }
}
void test_pazaak_pc(const std::filesystem::path& root) {
    using namespace k1;
    if(!std::filesystem::exists(root/"modules"/"danm13.rim"))return;
    auto db=std::make_shared<Resources>(root);
    auto rules=load_rules(*db);
    auto origin=rules.choices[2];
    auto actor=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
    Campaign game(db,load_module(root,"danm13",db.get()),actor,origin,"Test",93);
    auto pc=game.get(Campaign::player);
    pc->credits=800;
    game.add_item(pc->id,"g_i_pazdeck");
    game.add_item(pc->id,"g_i_pazcard_018");
    auto opponent=game.find("dan13_solaa");
    check(opponent);
    Pazaak panel;
    game.interface_command=[&](const ncs::Call& call){
        return call.name=="PlayPazaak" && panel.begin(game,call);
    };
    game.run("k_pdan_sol07",opponent);
    check(panel.active() && panel.phase==Pazaak::Phase::Wager && panel.maximum==120);
    check(panel.adjust(500) && panel.wager==120 && panel.adjust(-20) && panel.wager==100);
    check(panel.choose(game,0) && panel.phase==Pazaak::Phase::Setup);
    check(panel.choose(game,1));
    auto wild=std::find_if(panel.options.begin(),panel.options.end(),
        [](const auto& s){return s.find("+/-6")!=std::string::npos;});
    check(wild!=panel.options.end() && panel.choose(game,static_cast<std::size_t>(wild-panel.options.begin())));
    check(panel.choose(game,0) && panel.phase==Pazaak::Phase::Playing && game.pazaak_deck.size()==10);
    check(std::count(game.pazaak_deck.begin(),game.pazaak_deck.end(),17)==1);
    panel.cancel(game);
    check(panel.phase==Pazaak::Phase::Forfeit && panel.choose(game,0));
    for(int i=0;i<200 && !panel.match.finished();++i) {
        check(panel.active() && !panel.title.empty() && !panel.text.empty() && !panel.options.empty());
        check(panel.choose(game,panel.phase==Pazaak::Phase::Playing && panel.match.player.total()>=17?1:0));
    }
    check(panel.match.finished() && panel.active());
    const auto before=game.scripts_run;
    check(panel.choose(game,0) && !panel.active() && game.scripts_run>before);
    check(game.last_pazaak==(panel.match.player.wins==3) && pc->credits==(game.last_pazaak?900:700));
    check(game.faults.empty() && !panel.choose(game,0));
}
