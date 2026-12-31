// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "level.hpp"
#include "resources.hpp"
#include <random>

namespace k1 {
struct Entity;

struct FeatChoice {
    int id = -1;
    std::string name, description, icon;
    int priority = -1;
    bool regular = false, bonus = false;
};

class FeatRules {
public:
    explicit FeatRules(const Resources&);
    std::vector<FeatChoice> choices(const Rules&,const Character&,const std::vector<int>& known,
                                    FeatGain remaining) const;
private:
    const Resources& db_;
    TwoDA classes_, feats_;
};

// References to the resources and game rules must outlive this screen.
class Chargen {
public:
    explicit Chargen(const Resources&,const Rules&,std::size_t selection=2);
    std::size_t choice = 2;
    Character hero;
    int face = 0, alignment = 50;
    std::string name;
    std::vector<FeatChoice> feats;
    std::vector<int> granted;
    int selected_feat = -1;

    void choose(std::size_t selection);
    void reset();
    void recommend();
    void cycle_face(int delta);
    void cycle_feat(int delta);
    void random_name();
    bool adjust(std::size_t ability,int delta);
    bool set_name(std::string value);
    bool ready() const;
    int points() const;
    int cost(std::size_t ability) const;
    int appearance() const;
    int portrait() const;
    std::string portrait_ref() const;
    // Apply before begin(). Does not change location, inventory, or story state.
    void apply(Entity& player) const;

private:
    const Resources& db_;
    const Rules& rules_;
    FeatRules feat_rules_;
    TwoDA portraits_;
    std::vector<int> faces_;
    std::vector<std::string> filter_;
    std::mt19937 rng_;
    void refresh(bool keep);
    bool valid_name(const std::string&) const;
};
} // namespace k1
