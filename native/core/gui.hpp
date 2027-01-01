// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "resources.hpp"
#include "ncs.hpp"
#include <array>

namespace k1 {
class Campaign;
class TextureSource;
struct Entity;
struct GuiRect {
    float left=0,top=0,width=0,height=0;
};
struct GuiBorder {
    std::string corner,edge,fill;
    int style=0,dimension=0,inset=0;
    std::array<float,3> color{{1,1,1}};
    bool pulse=false;
};
struct GuiControl {
    int type=0,id=-1,parent_id=-1,layer=0;
    std::string tag,parent,text,font;
    GuiRect rect;
    GuiBorder border,highlight,selected,highlight_selected,progress;
    std::array<float,3> color{{1,1,1}},text_color{{1,1,1}};
    std::array<int,4> move{{-1,-1,-1,-1}}; // left, right, up, down
    int alignment=0,maximum=0,value=0,padding=0;
    bool checked=false,loop=false,from_left=false,pulse=false;
    std::string thumb,direction;
    std::vector<GuiControl> children; // list prototype and scrollbar
};
class GuiLayout {
public:
    GuiLayout(const Resources&,std::string resref);
    GuiControl root;
    std::vector<GuiControl> controls;
    const GuiControl* find(std::string tag) const;
    const GuiControl* find(int id) const;
    GuiRect fit(const GuiControl&,float width,float height) const;
};
struct HudImage {
    GuiRect rect;
    std::string texture;
    float fill=1,opacity=1;
};
class GuiIcons {
public:
    explicit GuiIcons(const Resources& db);
    std::string item(TextureSource& gui,const Entity&) const;
    std::string portrait(TextureSource& gui,const Entity&) const;
    // Coordinates relative to the upper-left of the original party stack.
    // A partially filled vertical meter reveals the bottom of its texture.
    std::vector<HudImage> party(TextureSource& gui,const Campaign& game) const;
    const std::string& target_frame() const {return target_;}
    std::string describe(const Campaign&,const Entity& owner,const Entity& item) const;
private:
    struct Slot {
        HudImage back,face,hp,life,fp,force,level,down,disabled,bonus,penalty;
    };
    std::array<Slot,3> slots_;
    std::string target_;
    TwoDA items_,portraits_;
    std::vector<std::string> property_names_;
    std::map<int,std::vector<std::string>> types_,costs_;
};
struct CreditLine {
    std::string text;
    float y=0; // normalized to the viewport, 0 at top
    bool heading=false;
};
class Credits {
public:
    bool transparent=false;
    bool begin(const Resources&,const ncs::Call&);
    void tick(float seconds);
    bool active() const {return running_;}
    void cancel() {running_=false;}
    std::vector<CreditLine> visible() const;
private:
    std::vector<CreditLine> lines_;
    bool running_=false;
    float offset_=0;
};
class ReturnToBase {
public:
    bool begin(Campaign&);
    bool active() const {return open_;}
    bool choose(Campaign&,std::size_t index);
    void cancel(Campaign&);
    std::string title,text;
    std::vector<std::string> options;
private:
    bool open_=false;
    std::string area_;
};
class Tutorial {
public:
    bool begin(Campaign&,const ncs::Call&);
    bool active() const {return page_<pages_.size();}
    bool choose(Campaign&,std::size_t index);
    void cancel(Campaign&);
    std::string title,text;
    std::vector<std::string> options;
private:
    std::vector<std::string> pages_;
    std::size_t page_=0;
    void refresh(const Campaign&);
};
} // namespace k1
