// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ncs.hpp"
#include <array>
#include <random>

namespace k1 {
class Campaign;
struct PazaakCard {
    int value=0;
    bool reversible=false;
    std::string label() const;
};
struct PazaakSeat {
    std::array<PazaakCard,4> hand{};
    std::vector<int> board;
    int wins=0;
    bool stood=false;
    int total() const;
    int remaining() const;
};
class PazaakMatch {
public:
    using Deck=std::array<PazaakCard,10>;
    enum class Outcome { Playing,Tie,Player,Opponent };
    PazaakSeat player,opponent;
    Outcome result=Outcome::Playing;
    bool played=false;
    void deal(std::mt19937&,Deck mine,Deck theirs);
    bool next_set(std::mt19937&);
    bool play(std::size_t index,bool flip=false);
    bool turn(bool stand);
    bool finished() const;
private:
    std::array<int,40> deck_{};
    std::size_t draw_=0;
    void start(std::mt19937&);
    void draw(PazaakSeat&);
    void respond();
    bool score();
};

class Pazaak {
public:
    enum class Phase { Closed,Wager,Setup,Playing,Result,Forfeit };
    Phase phase=Phase::Closed;
    PazaakMatch match;
    std::string title,text;
    std::vector<std::string> options;
    int wager=0,maximum=0;
    bool tutorial=false;
    bool begin(Campaign&,const ncs::Call& call);
    bool active() const {return phase!=Phase::Closed;}
    bool choose(Campaign&,std::size_t index);
    bool adjust(int delta);
    void cancel(Campaign&);
private:
    enum class Move { Wager,Add,Remove,Deal,Play,Flip,Draw,Stand,Quit,Resume,Finish,Continue };
    struct Choice { Move move; int index; };
    std::array<int,18> owned_{},chosen_{};
    std::vector<Choice> moves_;
    PazaakMatch::Deck opponent_{};
    const Resources* db_=nullptr;
    std::string script_,player_name_,opponent_name_;
    ncs::Object owner_=0,other_=0;
    int tip_=0;
    void refresh();
    void setup();
    void finish(Campaign&,bool won,bool stakes);
};
} // namespace k1
