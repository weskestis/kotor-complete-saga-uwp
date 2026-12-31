// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ncs.hpp"
#include <map>

namespace k1 {
class Campaign;
struct Entity;
class UpgradeScreen {
public:
    using Id=ncs::Object;
    bool begin(Campaign&,const ncs::Call&);
    bool active() const {return open_;}
    bool choose(Campaign&,std::size_t index);
    void cancel(Campaign&);
    Id item() const {return target_;}
    std::string title,text;
    std::vector<std::string> options;
private:
    enum class Action { Select,Attach,Detach,Color,Assemble,Back };
    struct Button { Action action; Id value; };
    struct Part { std::string ref,name; int kind=0; };
    struct Crystal { std::string ref,name,short_ref,long_ref,double_ref; };
    std::vector<Button> buttons_;
    std::vector<Part> parts_;
    std::vector<Crystal> colors_;
    Id target_=0;
    std::uint32_t mask_=0;
    int initial_color_=-1,color_=-1;
    bool open_=false,fixed_=false;
    void refresh(Campaign&);
    void select(const Entity&);
    bool assemble(Campaign&);
    void clear();
};
} // namespace k1
