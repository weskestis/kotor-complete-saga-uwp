// SPDX-License-Identifier: GPL-3.0-or-later
#include "pazaak.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace k1 {
namespace {
PazaakCard card(int index) {
    return {index%6+1,index>=12};
}
PazaakCard side(int index) {
    auto c=card(index);
    if(index>=6 && index<12)c.value=-c.value;
    return c;
}
int side_index(const PazaakCard& c) {
    return (c.reversible?12:c.value<0?6:0)+std::abs(c.value)-1;
}
PazaakMatch::Deck read_deck(const TwoDA& table,int row) {
    PazaakMatch::Deck out;
    for(std::size_t i=0;i<out.size();++i) {
        const auto& field=table.get(row,"card"+std::to_string(i));
        if(field.size()!=2 || field[1]<'1' || field[1]>'6' ||
           (field[0]!='+' && field[0]!='-' && field[0]!='*'))
            throw std::runtime_error("Invalid card in PazaakDecks.2da");
        out[i]={(field[0]=='-'?-1:1)*(field[1]-'0'),field[0]=='*'};
    }
    return out;
}
std::string board(const PazaakSeat& seat) {
    std::string s;
    for(int v:seat.board)s+="  "+std::to_string(v);
    return s+"  =  "+std::to_string(seat.total());
}
}
std::string PazaakCard::label() const {
    return !value?"":reversible?"+/-"+std::to_string(std::abs(value)):
           (value>0?"+":"")+std::to_string(value);
}
int PazaakSeat::total() const {
    return std::accumulate(board.begin(),board.end(),0);
}
int PazaakSeat::remaining() const {
    return static_cast<int>(std::count_if(hand.begin(),hand.end(),[](auto c){return c.value!=0;}));
}

// K1 rules text in PC dialog.tlk, entry 32842. The shared main deck has four
// copies each of 1..10. Side cards are dealt once for the entire match.
void PazaakMatch::deal(std::mt19937& rng,Deck mine,Deck theirs) {
    auto hand=[&](PazaakSeat& seat,Deck cards) {
        seat={};
        std::shuffle(cards.begin(),cards.end(),rng);
        std::copy_n(cards.begin(),seat.hand.size(),seat.hand.begin());
    };
    hand(player,mine);
    hand(opponent,theirs);
    start(rng);
}
void PazaakMatch::start(std::mt19937& rng) {
    for(std::size_t i=0;i<deck_.size();++i)deck_[i]=static_cast<int>(i%10)+1;
    std::shuffle(deck_.begin(),deck_.end(),rng);
    draw_=0;
    for(auto seat:{&player,&opponent}) {seat->stood=false;seat->board.clear();}
    result=Outcome::Playing;
    played=false;
    draw(player);
}
bool PazaakMatch::finished() const {return player.wins>=3 || opponent.wins>=3;}
bool PazaakMatch::next_set(std::mt19937& rng) {
    if(finished() || result==Outcome::Playing)return false;
    start(rng);
    return true;
}
void PazaakMatch::draw(PazaakSeat& seat) {
    if(!seat.stood && seat.board.size()<9)seat.board.push_back(deck_.at(draw_++));
    if(seat.board.size()==9)seat.stood=true;
}
bool PazaakMatch::play(std::size_t index,bool flip) {
    if(played || result!=Outcome::Playing || player.stood || player.board.empty() ||
       index>=player.hand.size() || player.board.size()>=9)return false;
    auto& c=player.hand[index];
    if(!c.value || (flip && !c.reversible))return false;
    player.board.push_back(flip?-c.value:c.value);
    c={};
    played=true;
    if(player.board.size()==9)player.stood=true;
    return true;
}
void PazaakMatch::respond() {
    if(opponent.stood)return;
    draw(opponent);
    const int ours=opponent.total(),theirs=player.total();
    if(opponent.stood || (player.stood && ours<=20 && ours>theirs)) {
        opponent.stood=true;
        return;
    }
    // The policy sees public cards and its own hand. Save limited side
    // cards for a bust, a winning score, or an exact twenty.
    int best=-1,use=-1,value=0;
    for(std::size_t i=0;i<opponent.hand.size();++i) {
        const auto& c=opponent.hand[i];
        if(!c.value)continue;
        for(int sign:{1,-1}) {
            if(sign<0 && !c.reversible)continue;
            int v=sign*c.value,total=ours+v;
            if(total>20 || total<best)continue;
            if(ours>20 || (player.stood && total>theirs) || total==20) {
                best=total;
                use=static_cast<int>(i);
                value=v;
            }
        }
    }
    if(use>=0) {
        opponent.board.push_back(value);
        opponent.hand[use]={};
    }
    int total=opponent.total();
    opponent.stood=opponent.board.size()==9 || total==20 ||
        (player.stood?total>theirs:total>=17);
}
bool PazaakMatch::score() {
    int p=player.total(),o=opponent.total();
    if(p>20)result=Outcome::Opponent;
    else if(o>20)result=Outcome::Player;
    else if(!player.stood || !opponent.stood)return false;
    else if(p==o)result=Outcome::Tie;
    else result=p>o?Outcome::Player:Outcome::Opponent;
    if(result==Outcome::Player)++player.wins;
    if(result==Outcome::Opponent)++opponent.wins;
    return true;
}
bool PazaakMatch::turn(bool stand) {
    if(result!=Outcome::Playing || player.board.empty())return false;
    player.stood|=stand;
    if(score())return true;
    do {
        respond();
        if(score())return true;
    } while(player.stood);
    played=false;
    draw(player);
    if(player.stood) {
        if(score())return true;
        while(!opponent.stood) {
            respond();
            if(score())return true;
        }
    }
    return true;
}

bool Pazaak::begin(Campaign& game,const ncs::Call& call) {
    if(active() || call.name!="PlayPazaak" || call.args.size()<3)return false;
    auto pc=game.get(game.main_pc());
    if(!pc)return false;
    const auto table=game.db->table("pazaakdecks");
    const int row=call.args[0].i;
    if(row<0 || static_cast<std::size_t>(row)>=table.rows())return false;
    db_=game.db.get();
    owner_=call.self;
    script_=call.args[1].s;
    tutorial=call.args.size()>3 && call.args[3].i!=0;
    other_=call.args.size()>4?call.args[4].object:0;
    auto other=game.get(other_);
    player_name_=pc->name.empty()?db_->text(32339):pc->name;
    opponent_name_=other && !other->name.empty()?other->name:db_->text(32340);
    opponent_=read_deck(table,row);
    maximum=tutorial?0:std::max(0,std::min(game.entities.at(Campaign::player).credits,call.args[2].i));
    wager=maximum>0?1:0;
    match={};
    tip_=0;
    owned_.fill(0);
    for(auto c:read_deck(table,0))++owned_.at(side_index(c));
    chosen_=owned_;
    for(auto member:game.story.party)if(auto actor=game.get(member))
        for(auto id:actor->inventory)if(auto item=game.get(id)) {
            if(item->item.base_item!=86)continue;
            // UTI ModelVariation 1..6 reversible, 7..12 blue, 13..18 red.
            int model=item->item.model_variation;
            if(model>=1 && model<=18) {
                auto& n=owned_[(model+11)%18];
                n=std::min(10,n+std::clamp(item->item.stack,0,10));
            }
        }
    if(game.pazaak_deck.size()==10) {
        std::array<int,18> previous{};
        bool valid=true;
        for(int id:game.pazaak_deck) {
            if(id<0 || id>=18 || ++previous[id]>owned_[id]) {valid=false;break;}
        }
        if(valid)chosen_=previous;
    }
    phase=maximum?Phase::Wager:Phase::Setup;
    refresh();
    return true;
}
void Pazaak::setup() {
    phase=Phase::Setup;
    tip_=0;
}
bool Pazaak::adjust(int delta) {
    if(phase!=Phase::Wager || !delta)return false;
    wager=static_cast<int>(std::clamp<std::int64_t>(std::int64_t(wager)+delta,1,maximum));
    refresh();
    return true;
}
void Pazaak::finish(Campaign& game,bool won,bool stakes) {
    if(!active())return;
    if(stakes && wager>0) {
        auto& credits=game.entities.at(Campaign::player).credits;
        credits=static_cast<int>(std::clamp<std::int64_t>(
            std::int64_t(credits)+(won?wager:-wager),0,2147483647));
    }
    game.last_pazaak=won?1:0;
    phase=Phase::Closed;
    options.clear();
    moves_.clear();
    auto script=std::move(script_);
    const auto actor=game.get(owner_)?owner_:game.get(other_)?other_:game.main_pc();
    if(!script.empty())game.run(script,actor,{game.main_pc()});
}
void Pazaak::cancel(Campaign& game) {
    if(phase==Phase::Closed)return;
    if(phase==Phase::Setup || phase==Phase::Wager) {finish(game,false,false);return;}
    if(match.finished()) {finish(game,match.player.wins>=3,true);return;}
    if(phase==Phase::Forfeit)phase=match.result==PazaakMatch::Outcome::Playing?Phase::Playing:Phase::Result;
    else phase=Phase::Forfeit;
    refresh();
}
bool Pazaak::choose(Campaign& game,std::size_t index) {
    if(!active() || index>=moves_.size())return false;
    const auto [move,item]=moves_[index];
    switch(move) {
    case Move::Wager:setup();break;
    case Move::Add:++chosen_.at(item);break;
    case Move::Remove:--chosen_.at(item);break;
    case Move::Deal: {
        PazaakMatch::Deck mine{};
        std::size_t n=0;
        for(std::size_t i=0;i<chosen_.size();++i)
            for(int j=0;j<chosen_[i];++j)mine.at(n++)=side(static_cast<int>(i));
        if(n!=10)return false;
        game.pazaak_deck.clear();
        for(auto c:mine)game.pazaak_deck.push_back(side_index(c));
        match.deal(game.rng,mine,opponent_);
        phase=Phase::Playing;
        break;
    }
    case Move::Flip:case Move::Play:
        if(!match.play(item,move==Move::Flip))return false;
        if(match.player.stood)match.turn(true);
        break;
    case Move::Stand:case Move::Draw:
        if(!match.turn(move==Move::Stand))return false;
        ++tip_;
        break;
    case Move::Continue:
        if(!match.next_set(game.rng))return false;
        phase=Phase::Playing;
        break;
    case Move::Quit:case Move::Resume:cancel(game);return true;
    case Move::Finish:finish(game,match.player.wins>=3,true);return true;
    }
    if(phase==Phase::Playing && match.result!=PazaakMatch::Outcome::Playing)phase=Phase::Result;
    refresh();
    return true;
}

void Pazaak::refresh() {
    auto label=[&](int ref){return db_->text(ref);};
    auto add=[&](Move move,int ref,int index=0,std::string suffix={}) {
        moves_.push_back({move,index});
        options.push_back(label(ref)+suffix);
    };
    moves_.clear();
    options.clear();
    text.clear();
    title=label(32473);
    if(phase==Phase::Wager) {
        title=label(32320);
        text=label(32321)+" "+std::to_string(maximum)+"\n"+label(545)+"   <  "+std::to_string(wager)+"  >";
        add(Move::Wager,42393);
        add(Move::Quit,42172);
        return;
    }
    if(phase==Phase::Setup) {
        title=label(32323);
        const int count=std::accumulate(chosen_.begin(),chosen_.end(),0);
        text=label(32327)+" ("+std::to_string(count)+"/10)\n";
        for(int i=0;i<18;++i)for(int j=0;j<chosen_[i];++j)text+=side(i).label()+"  ";
        if(tutorial)text+="\n"+label(38627);
        if(count==10)add(Move::Deal,32325);
        else for(int i=0;i<18;++i)if(chosen_[i]<owned_[i])
            add(Move::Add,38601,i,"  "+side(i).label()+"  x"+std::to_string(owned_[i]-chosen_[i]));
        for(int i=0;i<18;++i)if(chosen_[i])add(Move::Remove,38602,i,"  "+side(i).label());
        add(Move::Quit,42172);
        return;
    }
    if(phase==Phase::Forfeit) {
        title=label(42172)+"?";
        text=label(42393)+"  "+std::to_string(wager);
        add(Move::Resume,38623);
        add(Move::Finish,42172);
        return;
    }
    title=player_name_+"    "+std::to_string(match.player.wins)+" : "+
          std::to_string(match.opponent.wins)+"    "+opponent_name_;
    text=opponent_name_+board(match.opponent)+"    ("+std::to_string(match.opponent.remaining())+")";
    if(match.opponent.stood)text+="  "+label(32333);
    text+="\n"+player_name_+board(match.player)+"\n"+label(32328);
    for(auto c:match.player.hand)if(c.value)text+="    "+c.label();
    if(phase==Phase::Result) {
        if(match.finished()) {
            text+="\n"+label(match.player.wins>=3?32336:32337);
            add(Move::Finish,1580);
        } else {
            text+="\n"+label(match.result==PazaakMatch::Outcome::Tie?32338:
                            match.result==PazaakMatch::Outcome::Player?32334:32335);
            add(Move::Continue,38623);
        }
        return;
    }
    if(tutorial && tip_<4)text+="\n"+label(38631+tip_);
    add(Move::Draw,32332);
    add(Move::Stand,32333);
    if(!match.played)for(int i=0;i<4;++i) {
        auto c=match.player.hand[i];
        if(!c.value)continue;
        add(Move::Play,32330,i,"  "+PazaakCard{c.value,false}.label());
        if(c.reversible)add(Move::Flip,32330,i,"  "+PazaakCard{-c.value,false}.label());
    }
    add(Move::Quit,42172);
}
} // namespace k1
