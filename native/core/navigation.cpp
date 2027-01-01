// SPDX-License-Identifier: GPL-3.0-or-later
#include "navigation.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace k1 {
namespace {
using P=Position;
P point(const Pose& pose){return {pose.x,pose.y,pose.z};}
P eyes(P p){p.z+=1.3f;return p;}
float distance(P a,P b){return std::hypot(a.x-b.x,a.y-b.y);}
float cost(P a,P b){return std::hypot(distance(a,b),a.z-b.z);}
struct Route {
    std::deque<P> waypoints;
    P goal{};
    float nearest=std::numeric_limits<float>::infinity();
    double expires=0,blocked=0,next_event=0;
    int steer=1;
};
struct Node {
    P feet{};
    bool usable=false;
};
}

struct Navigation::State {
    Campaign& game;
    const WalkMesh& walk;
    const Movement& world;
    std::vector<Node> nodes;
    std::map<Id,Route> routes;
    State(Campaign& g,const WalkMesh& w,const Movement& obstacles):game(g),walk(w),world(obstacles){
        for(auto& p:g.module.path_points){
            Node node{{p.x,p.y,g.module.entry.z}};
            node.usable=walk.snap(node.feet);
            nodes.push_back(node);
        }
    }
    // An unobstructed ray can pass over an abyss or a low railing. Test
    // proposed shortcuts against the walkable floor itself in short sweeps.
    bool crosses(P start,P end) const {
        const float d=distance(start,end);
        if(d>24||!world.visible(eyes(start),eyes(end)))return false;
        if(d<.05f)return std::abs(start.z-end.z)<.75f;
        const int steps=std::max(1,static_cast<int>(std::ceil(d/1.5f)));
        float dx=(end.x-start.x)/steps,dy=(end.y-start.y)/steps;
        auto p=start;
        for(int i=1;i<=steps;++i){
            if(!walk.move(p,dx,dy))return false;
            if(distance(p,{start.x+dx*i,start.y+dy*i,0})>.22f)return false;
        }
        return std::abs(p.z-end.z)<.75f;
    }
    // The PC PTH resource supplies the long-range graph. Authored links
    // can turn at the edge of a ramp, so check dynamic blockers separately.
    std::deque<P> plan(P start,P goal) const {
        std::deque<P> result;
        if(nodes.empty()||crosses(start,goal))return result;
        Movement dynamic;
        for(const auto& b:world.blockers)if(!b.round)dynamic.blockers.push_back(b);
        auto n=nodes.size();
        std::vector<float> distance_to(n,std::numeric_limits<float>::infinity());
        std::vector<std::size_t> parent(n,n);
        using Edge=std::pair<float,std::size_t>;
        std::priority_queue<Edge,std::vector<Edge>,std::greater<>> open;
        std::vector<Edge> nearby;
        for(std::size_t i=0;i<n;++i)
            if(nodes[i].usable)nearby.emplace_back(cost(start,nodes[i].feet),i);
        std::sort(nearby.begin(),nearby.end());
        for(auto [len,i]:nearby){
            if(len>18||open.size()>=6)break;
            const auto& p=nodes[i].feet;
            if(!crosses(start,p))continue;
            distance_to[i]=len;
            open.emplace(len+cost(p,goal),i);
        }
        std::size_t last=n;
        std::vector<bool> closed(n);
        while(!open.empty()){
            auto current=open.top().second;open.pop();
            if(closed[current])continue;
            closed[current]=true;
            auto p=nodes[current].feet;
            if(crosses(p,goal)){last=current;break;}
            for(auto i:game.module.path_points.at(current).links) {
                if(i>=n||closed[i]||!nodes[i].usable)continue;
                auto q=nodes[i].feet;
                float len=distance_to[current]+cost(p,q);
                if(len>=distance_to[i]||!dynamic.visible(eyes(p),eyes(q)))continue;
                distance_to[i]=len;parent[i]=current;
                open.emplace(len+cost(q,goal),i);
            }
        }
        while(last<n){
            result.push_front(nodes[last].feet);
            last=parent[last];
        }
        return result;
    }
    // Local routing works on the exact walkmesh and object collision shapes.
    // A small grid connects around nearby furniture, other actors and corners
    // where the wide-area graph has no intermediate point.
    std::deque<P> detour(const Movement& local,P start,P dest) const {
        constexpr int width=17,center=width*width/2;
        constexpr float spacing=.62f;
        struct Tile {P p{};int prev=-1;float cost=0;};
        std::array<Tile,width*width> tiles{};
        std::array<bool,width*width> tried{};
        using Edge=std::pair<float,int>;
        std::priority_queue<Edge,std::vector<Edge>,std::greater<>> queue;
        tiles[center].p=start;
        queue.emplace(distance(start,dest),center);
        int best=center;
        float closest=distance(start,dest);
        int budget=64;
        while(!queue.empty()&&budget--){
            int id=queue.top().second;queue.pop();
            auto node=tiles[id];
            if(tried[id])continue;
            tried[id]=true;
            float gap=distance(node.p,dest);
            if(gap<closest){best=id;closest=gap;}
            if(gap<spacing||(gap+1.75f<distance(start,dest)&&world.visible(eyes(node.p),eyes(dest))))break;
            auto x=id%width,y=id/width;
            for(int dx=-1;dx<=1;++dx)for(int dy=-1;dy<=1;++dy){
                if(x+dx<0||x+dx>=width||y+dy<0||y+dy>=width)continue;
                auto next=id+dx+dy*width;
                if(tried[next])continue;
                auto g=node.cost+(dx&&dy?1.414214f:1.f)*spacing;
                if(tiles[next].prev>=0&&tiles[next].cost<=g)continue;
                P want{start.x+spacing*(x+dx-width/2),start.y+spacing*(y+dy-width/2),node.p.z};
                auto test=node.p;
                if(!local.move(walk,test,want.x-test.x,want.y-test.y)||distance(test,want)>.12f)continue;
                tiles[next]={test,id,g};
                queue.emplace(g+1.25f*distance(test,dest),next);
            }
        }
        std::deque<P> result;
        while(best!=center){
            result.push_front(tiles[best].p);
            best=tiles[best].prev;
        }
        return result;
    }

    bool step(Entity& actor,const Pose& destination,float stride){
        auto start=point(actor.pose),goal=point(destination);
        if(!walk.count()||!walk.snap(start))return false;
        if(std::abs(actor.pose.z-start.z)>2){
            // Some arrival waypoints sit well below the walkable floor.
            // Ground walkers placed there by script, preserving actors
            // intentionally staged off the floor elsewhere.
            if(actor.pose.z>start.z||std::none_of(game.module.objects.begin(),game.module.objects.end(),
               [&](const ObjectSpawn& o){return o.kind==ObjectKind::Waypoint&&cost(point(o.pose),point(actor.pose))<.01f;}))
                return false;
            actor.pose.z=start.z;
        }
        auto& route=routes[actor.id];
        if(game.now>=route.expires||cost(route.goal,goal)>1.75f){
            route.goal=goal;
            route.expires=game.now+1.8;
            route.nearest=std::numeric_limits<float>::infinity();
            route.waypoints=plan(start,goal);
        }
        auto& waypoints=route.waypoints;
        while(!waypoints.empty()&&distance(waypoints.front(),start)<.23f){
            waypoints.pop_front();
            route.nearest=std::numeric_limits<float>::infinity();
        }
        auto aim=waypoints.empty()?goal:waypoints.front();
        const float d=distance(start,aim);
        if(d<.001f)return false;
        // Long authored links can take many seconds to traverse. Replanning
        // on a fixed timer would repeatedly send the walker back to the
        // starting node when no intermediate PTH node exists.
        if(!waypoints.empty()&&d+.3f<route.nearest){
            route.nearest=d;
            route.expires=game.now+1.8;
        }
        Movement local=world;
        std::erase_if(local.blockers,[&](const Blocker& b){
            if(b.owner&&b.owner==actor.id)return true;
            if(b.owner)if(auto entity=game.get(b.owner);!entity||entity->dying||entity->open||!entity->active)return true;
            return distance(start,b.origin)>8+b.halfWidth+b.halfDepth;
        });
        // The renderer omits the controlled character from dynamic colliders.
        if(actor.id!=game.leader)if(auto p=game.get(game.leader);p&&!p->dying){
            Blocker b;
            b.owner=p->id;b.round=true;b.origin=point(p->pose);
            local.blockers.push_back(b);
        }
        stride=std::min(stride,d);
        float dx=(aim.x-start.x)/d,dy=(aim.y-start.y)/d;
        auto next=start;
        local.move(walk,next,stride*dx,stride*dy);
        float advance=dx*(next.x-start.x)+dy*(next.y-start.y);
        if(advance<stride*.28f){
            if(game.now>=route.blocked){
                route.blocked=game.now+.7;
                auto around=detour(local,start,aim);
                if(!around.empty()){
                    waypoints.insert(waypoints.begin(),around.begin(),around.end());
                    route.nearest=std::numeric_limits<float>::infinity();
                    route.expires=std::max(game.now+1.4,route.expires);
                    return false;
                }
            }
            // Sliding along a body just outside a grid sample should not
            // force a full replan on every frame.
            for(int sign:{route.steer,-route.steer}){
                auto test=start;
                if(local.move(walk,test,-sign*dy*stride,sign*dx*stride)&&distance(test,start)>stride*.8f){
                    next=test;
                    route.steer=sign;break;
                }
            }
            if(!actor.on_blocked.empty()&&game.now>=route.next_event){
                route.next_event=game.now+1;
                Id blocker=0;float nearest=2.1f;
                for(const auto& b:local.blockers) {
                    if((b.origin.x-start.x)*dx+(b.origin.y-start.y)*dy<0)continue;
                    auto len=distance(start,b.origin);
                    if(len<nearest&&b.owner){nearest=len;blocker=b.owner;}
                }
                game.run(actor.on_blocked,actor.id,{blocker});
                return false;
            }
        }
        auto moved=distance(start,next);
        if(moved<=.0001f)return false;
        actor.pose={next.x,next.y,next.z,(next.x-start.x)/moved,(next.y-start.y)/moved,0};
        return true;
    }
};
void Navigation::attach(Campaign& game,const WalkMesh& walk,const Movement& movement){
    state_=std::make_shared<State>(game,walk,movement);
    game.navigate=[weak=std::weak_ptr<State>(state_)](Entity& e,const Pose& goal,float stride) {
        auto state=weak.lock();
        return state&&state->step(e,goal,stride);
    };
}
bool Campaign::advance(Entity& actor,const Pose& destination,float stride){
    if(!(stride>0)||!std::isfinite(stride)||actor.removed||!actor.active||actor.dying)return false;
    if(stationary(actor))return false;
    if(navigate)return navigate(actor,destination,stride);
    auto& p=actor.pose;
    if(line_of_sight&&!line_of_sight(p,destination))return false;
    float d=distance(point(p),point(destination));
    if(d<.0001f)return false;
    auto step=std::min(d,stride);
    p.dir_x=(destination.x-p.x)/d;p.dir_y=(destination.y-p.y)/d;
    p.x+=p.dir_x*step;p.y+=p.dir_y*step;p.z+=(destination.z-p.z)*step/d;
    return true;
}
} // namespace k1
