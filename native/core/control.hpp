// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "session.hpp"
#include "pazaak.hpp"
#include "upgrade.hpp"
#include "galaxy.hpp"
#include "gui.hpp"
#include <string>
namespace k1 {
enum class Panel { Play, Pause, Inventory, Container, Journal, Abilities, Party, Dead, Roster, Store, Cards, Workshop, Galaxy, Map, Training, Transit, Tutorial };
struct Buttons {
    bool a=false,b=false,x=false,y=false,lb=false,rb=false,menu=false,view=false;
    bool up=false,down=false,left=false,right=false;
    bool held=false,map=false,powers=false;
    float forward=0,side=0,yaw=0,pitch=0;
};
// Directional repeat belongs to focus navigation only. Confirm, cancel,
// inventory use and ordinary world shortcuts always need a new press.
class MenuRepeat {
    unsigned prior=0;
    float delay=0,held=0;
public:
    unsigned update(unsigned direction,float dt);
};
struct Camera {
    Position eye{};
    float yaw=0, pitch=-.17f;
};
class Control {
public:
    explicit Control(Session& s);
    Panel panel=Panel::Play;
    Camera camera;
    std::size_t row=0;
    std::vector<Id> list;
    struct Sheet {
        std::size_t page=0;
        std::string title,body;
    } sheet;
    Id target=0,shop=0,failed_lock=0;
    LevelScreen levels;
    struct Move{
        int id,cost;
        bool power,offensive;
        std::string title,icon,text;
    };
    std::vector<Move> moves;
    struct Plan {Move action;Id target=0;};
    std::map<Id,std::deque<Plan>> orders;
    const std::deque<Plan>& plan() const;
    void process_orders(float dt);
    static bool destructible(const Entity& e);
    static bool receives_power(const Entity& e);
    Id suit_device() const;
    void show_actions();
    void actions(const Buttons&);
    Pazaak cards;
    UpgradeScreen workshop;
    GalaxyMap galaxy;
    ReturnToBase transit;
    Tutorial tutorial;
    bool buying=true,depositing=false;
    int markup=0,markdown=0;
    int quote(Id id) const;
    std::vector<Id> chosen,forced;
    bool editing_party=false;
    std::string leave_script;
    bool handle(const ncs::Call& c);
    void finish_party();
    void shop_input(const Buttons& p);
    bool hide=false;
    std::set<Id> orientation_lock,head_lock;
    bool hold_fade=false;
    double fade_wait=0;
    float fade=0;
    Position color{};
    double elapsed=0;
    std::uint64_t line=0;
    std::string toast;
    float timeout=0;
    void message(std::string what);
    void open(Panel page);
    void step(const Buttons& buttons,float dt);
    void reset_view();
    void update_camera();
    void refresh_list();
    static std::size_t cycle(std::size_t i,std::size_t n,int delta);
    bool paused() const;
    float yaw=0,pitch=-.17f;
private:
    Session& s;
    std::vector<Id> targets;
    std::vector<int> required_slots;
    std::map<Id,int> last_roster;
    Id pinned=0,tracked=0;
    bool wait_for_stick_release=false;
    void select(int direction);
    void move(const Buttons& input,float dt);
    void items(const Buttons&);
    void party(const Buttons&);
    void fill_sheet();
    void world(const Buttons&,float dt);
};
}
