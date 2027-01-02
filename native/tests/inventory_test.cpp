#include "campaign.hpp"
#include "catalog.hpp"
#include "appearance.hpp"
#include "animation.hpp"
#include "session.hpp"
#include <stdexcept>
#include <set>

#include <algorithm>
namespace {
void require(bool ok) {
 if(!ok) throw std::runtime_error("PC inventory or appearance mismatch");
}
}
void test_inventory_pc(const std::filesystem::path& root){
 using namespace k1;
 auto db=std::make_shared<Resources>(root);
 auto m=load_module(db->root(),"end_m01aa",db.get());
 auto rules=load_rules(*db);
 if(!db->has("nwscript",2009) || !db->has("g_w_blstrpstl001",2025))return;
 Appearance looks(*db);
 std::set<int> faces;
 for(auto origin:rules.choices){
  auto actor=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
  Campaign g(db,m,actor,origin,"Test",looks.player(origin.profession,origin.gender));
  auto player=g.get(Campaign::player);
  auto box=g.get(g.find("end_locker01"));
  require(box);
  require(box->inventory.size()==4);
  auto bag=box->inventory;
  for(auto item:bag)g.transfer(item,player->id);
  int units=0;
  for(auto item:player->inventory)units+=g.get(item)->item.stack;
  require(box->inventory.empty() && units==4);
  for(auto item:player->inventory) {
   auto t=g.get(item);
   auto slot=g.gear.slot(*player,*t);if(slot)g.equip(player->id,item,slot);
   require(t->equipped==slot);
  }
  auto sword=g.owned(player->id,"g_w_shortswrd01");
  auto clothes=g.owned(player->id,"G_A_CLOTHES01");
  require(sword && clothes && g.get(sword)->equipped==16 && g.get(clothes)->equipped==2);
  auto stats=g.gear.stats(g,*player);
  require(stats.main.base_item==4 && stats.main.min_damage==1 && stats.main.max_damage==6);
  auto blaster=g.add_item(player->id,"g_w_blstrpstl001");require(blaster);
  g.equip(player->id,blaster,32);
  require(!g.get(blaster)->equipped); // mixed weapons
  g.equip(player->id,blaster,16);
  require(!g.get(sword)->equipped && g.get(blaster)->equipped==16);
  auto pistol2=g.add_item(player->id,"g_w_blstrpstl001");
  g.equip(player->id,pistol2,32);
  require(g.get(pistol2)->equipped && g.gear.stats(g,*player).dual);
  g.equip(player->id,sword,16);
  require(!g.get(pistol2)->equipped && !g.get(blaster)->equipped);
  auto saber=g.add_item(player->id,"g_w_lghtsbr01");
  require(saber && !g.gear.allowed(*player,*g.get(saber)));
  auto credits=g.add_item(box->id,"g_i_credits001");
  require(credits && g.get(credits)->item.stack==5);
  g.transfer(credits,player->id);
  require(player->credits==5 && !g.get(credits));
  auto coin=g.add_item(player->id,"g_i_credits001",60);
  require(!coin && player->credits==65);
  g.get(clothes)->item.plot=true;
  g.transfer(clothes,box->id);
  require(g.get(clothes)->owner==player->id);
  // Leviathan's prisoner setup calls GiveItem even on equipped plot items.
  ncs::Call give;
  give.self=box->id;
  give.name="GiveItem";
  give.args={ncs::Value::obj(clothes),ncs::Value::obj(box->id)};
  g.dispatch(give);
  require(g.get(clothes)->owner==box->id && !g.get(clothes)->equipped);
  g.transfer(clothes,player->id);
  require(g.get(clothes)->owner==player->id && g.get(clothes)->item.plot);
  g.transfer(sword,box->id);
  require(g.get(sword)->owner==box->id && !g.get(sword)->equipped);
  g.remove(box->id);
  require(!g.get(sword) && !g.get(box->id));
  require(looks.portraits(origin.gender)==15);
  for(int i=0;i<looks.portraits(origin.gender);++i) {
   player->appearance=looks.player(origin.profession,origin.gender,i);
   require(faces.insert(player->appearance).second);
   auto spec=looks.model(g,*player);
   require(!spec.body.empty() && !spec.head.empty() && !spec.skin.empty());
  }
  require(looks.player(origin.profession,origin.gender,-1)==player->appearance);
 }
 require(faces.size()==90);
 if(!std::filesystem::exists(root/"modules"))return;
 std::size_t modules=0, placed=0, templates=0, resolved=0;
 const auto origin=rules.choices.front();
 auto actor=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
 if(db->has("p_cand",2027)){
  // Leviathan's locker script repeatedly transfers the first inventory
  // item. Canderous' regeneration is a permanent hide, not loot.
  Campaign g(db,Module{},actor,origin,"Test",looks.player(origin.profession,origin.gender));
  const auto owner=g.add(g.module.spawn(ObjectKind::Creature,"p_cand",db.get()));
  auto invoke=[&](const char* name,std::vector<ncs::Value> args){
   ncs::Call c;c.name=name;c.self=owner;c.args=std::move(args);
   return g.dispatch(c).object;
  };
  using V=ncs::Value;
  auto equipped=[&](int slot){return invoke("GetItemInSlot",{V::integer(slot),V::obj(owner)});};
  auto first=[&]{return invoke("GetFirstItemInInventory",{V::obj(owner)});};
  auto next=[&]{return invoke("GetNextItemInInventory",{V::obj(owner)});};
  const auto hide=equipped(17),weapon=equipped(4);
  const auto after=g.add_item(owner,"g_i_medeqpmnt01");
  require(hide && weapon && after && g.gear.stats(g,*g.get(owner)).regeneration>0);
  auto visible=g.get(owner)->inventory;
  visible.erase(std::remove(visible.begin(),visible.end(),hide),visible.end());
  std::vector<Id> seen;
  for(auto id=first();id;id=next())seen.push_back(id);
  require(seen==visible && seen.back()==after && std::find(seen.begin(),seen.end(),weapon)!=seen.end());
  for(auto id:visible){
   require(first()==id);
   invoke("GiveItem",{V::obj(id),V::obj(g.player)});
   require(g.get(id)->owner==g.player && !g.get(id)->equipped);
  }
  require(!first() && !next() && equipped(17)==hide && g.get(hide)->owner==owner);
  require(g.gear.stats(g,*g.get(owner)).regeneration>0);
 }
 {
  // A Taris duelist can drop to 1 HP at blaster range. His damage
  // script clears his actions just before calling SurrenderToEnemies.
  Campaign g(db,Module{},actor,origin,"Test",looks.player(origin.profession,origin.gender));
  auto& pc=g.entities.at(g.player);
  ObjectSpawn spawn;
  spawn.kind=ObjectKind::Creature;
  spawn.faction=1;
  spawn.pose=pc.pose;
  spawn.pose.x+=19.f;
  auto& duelist=g.entities.at(g.add(spawn));
  spawn.pose.y+=30.f;
  auto& other=g.entities.at(g.add(spawn));
  other.target=pc.id;
  g.attack(pc.id,duelist.id);
  ncs::Call c;
  c.self=duelist.id;
  c.name="ClearAllActions";g.dispatch(c);
  require(!duelist.target && duelist.last_enemy==pc.id && pc.target==duelist.id);
  c.name="SurrenderToEnemies";g.dispatch(c);
  require(!pc.target && g.reputation(&duelist,&pc)==50 && g.reputation(&pc,&duelist)==50);
  require(other.target==pc.id && g.reputation(&pc,&other)==0 && pc.reputation.empty());
 }
 if(std::filesystem::exists(root/"modules"/"manm26ae.rim")) {
  using V=ncs::Value;
  Campaign g(db,load_module(root,"manm26ae",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  g.code="manm26ae";
  auto invoke=[&](const char* command,std::vector<V> args){
   ncs::Call c;
   c.name=command;
   c.self=g.player;
   c.id=static_cast<std::uint16_t>(g.actions.find(command));
   c.result=g.actions.at(c.id).result;
   c.args=std::move(args);
   c.supplied=c.args.size();
   return g.dispatch(c);
  };
  auto location=invoke("Location",{V::vector(3,4,5),V::real(90.f)});
  auto create=[&](ObjectKind kind,const std::string& name){
   return invoke("CreateObject",{V::integer(static_cast<int>(kind)),V::string(name),location,V::integer(0)}).object;
  };
  auto waypoint=create(ObjectKind::Waypoint,"Runtime_Waypoint_Tag");
  require(waypoint && g.get(waypoint)->tag=="Runtime_Waypoint_Tag" && g.get(waypoint)->pose.z==5 &&
          invoke("GetWaypointByTag",{V::string("runtime_waypoint_tag")}).object==waypoint);
  auto item=create(ObjectKind::Item,"G_W_BLSTRPSTL001");
  require(item && !g.get(item)->owner && g.get(item)->item.resref=="g_w_blstrpstl001");
  auto witness=create(ObjectKind::Creature,"man26_ignus");
  require(witness && g.get(witness)->pose.x==3 && g.get(witness)->spawned);
  auto size=g.entities.size();
  require(!create(ObjectKind::Creature,"no_such_utc") && g.entities.size()==size);
  // The unmodified PC archives omit two cutscene UTCs referenced by the
  // recording in Sunry's trial. A failed request must not abort its script.
  if(g.module.has("k_pman_cutscene2",2010,db.get())){
   g.run("k_pman_cutscene2",g.find("man26_bigcomp"));
   require(g.faults.empty());
   if(!g.module.has("man26_cutelassa",2027,db.get()))
    require(g.missing.count("Object template man26_cutelassa"));
  }
 }
 if(std::filesystem::exists(root/"modules"/"korr_m37aa.rim")) {
  Campaign g(db,Module{},actor,origin,"Test",looks.player(origin.profession,origin.gender));
  auto tomb=load_module(root,"korr_m37aa",db.get());
  auto lock=tomb.spawn(ObjectKind::Door,"k37_doorlocked",db.get());
  require(lock.locked && lock.open_dc==28 && lock.hardness==5);
  auto& pc=g.entities.at(g.player);
  auto door=g.add(lock);
  auto& target=g.entities.at(door);
  g.begin();
  pc.skills[6]=0;
  pc.abilities[Str]=16;
  auto blade=g.add_item(pc.id,"g_w_shortswrd01");
  g.equip(pc.id,blade,16);
  require(!g.unlock(door) && g.bashable(door));
  for(auto flag:{&target.plot,&target.min_one_hp,&target.key_required,&target.is_static}){
   *flag=true;
   require(!g.bashable(door)&&!g.bash(door));
   g.damage(door,500,pc.id);
   require(target.hp==lock.hp && target.locked);
   *flag=false;
  }
  target.key_name="required_key";
  require(!g.bashable(door));
  target.key_name.clear();
  target.open_dc=100;
  require(!g.bashable(door));
  target.open_dc=lock.open_dc;
  target.hardness=50;
  require(!g.bash(door));
  target.hardness=lock.hardness;
  int experience=pc.xp;
  require(g.bash(door));
  for(int i=0;i<3000 && target.locked;++i)g.tick(.2f);
  require(!target.locked&&target.open&&!pc.target&&!g.bashable(door)&&experience==pc.xp);
  lock.kind=ObjectKind::Placeable;
  lock.has_inventory=true;
  auto container=g.add(lock);
  auto contents=g.add_item(container,"g_i_medeqpmnt01");
  require(g.bash(container));
  g.damage(container,lock.hp+lock.hardness,pc.id);
  require(g.interact(container)&&g.loot==container&&g.get(contents)->owner==container);
  g.transfer(contents,pc.id);
  require(g.get(contents)->owner==pc.id);
 }
 if(std::filesystem::exists(root/"modules"/"tat_m18aa.rim")) {
  Campaign game(db,load_module(root,"tat_m18aa",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  auto& pc=game.entities.at(Campaign::player);
  auto companion=game.add(game.module.spawn(ObjectKind::Creature,"p_juhani",db.get()));
  game.story.party.push_back(companion);
  std::vector<Id> clothes;
  for(int i=0;i<2;++i) {
   auto id=game.add(game.module.spawn(ObjectKind::Creature,"g_tuskenmale003",db.get()));
   auto items=game.get(id)->inventory;
   for(auto item:items) {
    auto obj=game.get(item);
    if(obj->resref=="g_w_rptnblstr01")require(!obj->drop);
    if(obj->resref=="tat17_sandperdis") {
     require(obj->drop);
     game.transfer(item,pc.id);
     clothes.push_back(item);
    }
   }
  }
  require(clothes.size()==2 && game.get(clothes[0]) && game.get(clothes[1]));
  game.equip(pc.id,clothes[0],2);
  game.equip(companion,clothes[1],2);
  require(game.get(clothes[0])->equipped==2 && game.get(clothes[1])->equipped==2 &&
          game.get(clothes[0])->owner==pc.id && game.get(clothes[1])->owner==companion);
  auto blaster=game.add_item(pc.id,"g_w_blstrpstl001",2);
  game.equip(pc.id,blaster,16);
  auto other=pc.inventory.back();
  require(other!=blaster && game.get(blaster)->item.stack==1 && game.get(other)->item.stack==1 &&
          game.get(other)->resref=="g_w_blstrpstl001" && !game.get(other)->equipped);
 }
 if(std::filesystem::exists(root/"modules"/"tar_m02ad.rim")) {
  Campaign g(db,load_module(root,"tar_m02ad",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  auto& pc=g.entities.at(Campaign::player);
  // Taris provides two routes to this disguise, a backpack and a fallen
  // officer. Check the actual stock template and its unsellable plot flag.
  auto pack=g.find("tar02_sithbp");
  if(!pack)pack=g.add(g.module.spawn(ObjectKind::Placeable,"backpack001",db.get()));
  auto armor=g.owned(pack,"ptar_sitharmor");
  require(armor && g.get(armor)->item.plot);
  g.transfer(armor,pc.id);
  const auto before=looks.model(g,pc).body;
  g.equip(pc.id,armor,g.gear.slot(g,pc,*g.get(armor)));
  require(g.get(armor)->equipped==2 && before!=looks.model(g,pc).body);
  require(g.gear.stats(g,pc).armor>=2);
  g.equip(pc.id,armor,0);
  require(before==looks.model(g,pc).body);
  auto add=[&](const std::string& ref) {
   auto id=g.add(g.module.spawn(ObjectKind::Creature,ref,db.get()));
   g.story.party={pc.id,id};
   return id;
  };
  auto& zaalbar=g.entities.at(add("p_zaalbar"));
  require(!g.gear.allowed(g,zaalbar,*g.get(armor)));
  auto& t3=g.entities.at(add("p_t3m4"));
  require(!g.gear.allowed(g,t3,*g.get(armor)));
  auto droid=g.gear.stats(g,t3);
  require(droid.immune(1) && droid.immune(2) && droid.immune(6) && !droid.immune(31));
  auto stimulant=g.add_item(pc.id,"g_i_adrnaline001");
  auto repair=g.add_item(pc.id,"g_i_drdrepeqp001");
  require(!use_item(g,t3.id,stimulant) && !use_item(g,pc.id,repair));
  require(g.get(stimulant) && g.get(repair));
  auto oil=g.add_item(pc.id,"g_i_drdutldev005");
  require(oil && hostile_item(*g.get(oil)));
  g.equip(t3.id,oil,128);
  t3.pose.x=pc.pose.x+4;
  require(!use_item(g,t3.id,oil,pc.id) && g.get(oil)->item.charges==10);
  auto plating=g.add_item(pc.id,"g_i_drdhvplat001");
  require(plating && !g.gear.slot(g,pc,*g.get(plating)));
  g.equip(t3.id,plating,g.gear.slot(g,t3,*g.get(plating)));
  require(g.get(plating)->owner==t3.id && g.get(plating)->equipped==2);
  auto wrists=[&](const std::string& ref) {
   auto id=g.add_item(pc.id,ref);
   require(id);
   g.equip(pc.id,id,g.gear.slot(g,pc,*g.get(id)));
   return g.get(id)->equipped;
  };
  require(wrists("g_i_frarmbnds01")==128 && wrists("g_i_frarmbnds01")==256);
  require(wrists("g_w_ionblstr01")==16 && wrists("g_w_blstrpstl001")==32);
  auto vs_droid=g.gear.stats(g,pc,&t3),vs_human=g.gear.stats(g,pc,&zaalbar);
  require(vs_droid.dual && vs_droid.main.damage_type==2048 &&
          vs_droid.main.max_damage==vs_human.main.max_damage+10);
  auto& carth=g.entities.at(add("p_carth"));
  auto coat=g.add_item(pc.id,"g_a_class4003");
  g.equip(carth.id,coat,g.gear.slot(g,carth,*g.get(coat)));
  auto gear=g.gear.stats(g,carth);
  require(gear.resist(19,256)==4 && gear.resist(19,1024)==19 && gear.casting_mask==1);
  require(!g.magic.equipment_allows(g,carth,35)&&g.magic.equipment_allows(g,carth,26));
  require(!g.magic.equipment_allows(g,pc,4));
  auto& mission=g.entities.at(add("p_mission"));
  require(g.gear.stats(g,mission).can_stealth);
  auto generator=g.owned(mission.id,"g_i_belt010");
  mission.stealth=true;
  g.equip(mission.id,generator,0);
  require(!mission.stealth && !g.gear.stats(g,mission).can_stealth &&
          g.get(generator)->owner==pc.id);
  g.equip(mission.id,generator,1024);
  require(g.gear.stats(g,mission).can_stealth);
  auto cannon=g.add_item(pc.id,"g_w_hvrptbltr002");
  require(!g.gear.slot(g,mission,*g.get(cannon)));
  mission.feats.push_back(16);
  auto implant=g.add_item(pc.id,"g1_i_implant303");
  require(implant);
  g.equip(mission.id,implant,g.gear.slot(g,mission,*g.get(implant)));
  require(g.gear.slot(g,mission,*g.get(cannon))==16);
  g.equip(mission.id,cannon,16);
  require(g.get(cannon)->equipped==16);
  g.equip(mission.id,implant,0);
  require(!g.get(cannon)->equipped && g.get(cannon)->owner==pc.id);
  auto loot=g.add_item(mission.id,"g_i_medeqpmnt01",3);
  stash(g,mission.id);
  require(g.get(loot)->owner==pc.id && g.get(loot)->item.stack==3 &&
          g.get(generator)->owner==mission.id && g.get(generator)->equipped==1024);
  // Dantooine's party selection scripts destroy the temporary scene
  // actor. A later spawn must still have the trained sheet and equipment.
  g.story.available[6]=mission.id;
  mission.slot=6;
  mission.xp=28000;
  mission.commandable=false;
  g.remove(mission.id);
  auto reserve=g.get(g.story.available.at(6));
  require(reserve && !reserve->active && reserve->id!=mission.id && !g.get(mission.id));
  require(reserve->slot==6 && reserve->commandable && g.find(reserve->tag)==0);
  auto scene=add("p_mission");
  require(g.find(reserve->tag)==scene && g.story.available.at(6)==reserve->id);
  require(!g.party_member(mission.id) && reserve->xp==28000 && reserve->feats==mission.feats);
  require(g.get(generator)->owner==reserve->id && g.get(generator)->equipped==1024);
  g.story.available.erase(6);
  g.remove(reserve->id);
  require(!g.get(generator));
  auto& juhani=g.entities.at(add("p_juhani"));
  g.equip(juhani.id,g.owned(juhani.id,"g_i_belt008"),0);
  require(g.gear.stats(g,juhani).can_stealth); // Force Camouflage
  auto& jolee=g.entities.at(add("p_jolee"));
  require(g.gear.stats(g,jolee).can_deflect && g.gear.stats(g,jolee).force_focus==2);
  auto saber=g.owned(jolee.id,"g_w_lghtsbr03");
  require(saber);
  g.equip(jolee.id,saber,0);
  int available=jolee.force;
  require(!g.magic.cast(g,jolee.id,pc.id,49) && jolee.force==available);
  require(!g.magic.cast(g,jolee.id,pc.id,6)); // passive dialog power
  jolee.alignment=100;
  require(g.magic.cost(g,jolee,46)==10 && g.magic.cost(g,jolee,43)==35);
  jolee.alignment=0;
  require(g.magic.cost(g,jolee,46)==35 && g.magic.cost(g,jolee,43)==10);
  jolee.alignment=50;
  require(g.magic.cost(g,jolee,46)==20 && g.magic.cost(g,jolee,43)==20);
  g.equip(jolee.id,saber,16);
  jolee.force=100;
  jolee.pose={2000,2000};
  ObjectSpawn dummy;
  dummy.kind=ObjectKind::Creature;
  dummy.faction=1;
  dummy.hp=dummy.max_hp=100;
  dummy.natural_ac=100;
  dummy.pose={2004,2000};
  auto& first=g.entities.at(g.add(dummy));
  require(!g.magic.cast(g,jolee.id,first.id,49) && jolee.force==100);
  first.pose.x=2016;
  require(!g.magic.cast(g,jolee.id,first.id,49) && jolee.force==100);
  first.pose.x=2006;
  require(g.magic.cast(g,jolee.id,first.id,49));
  require(first.hp>=82 && first.hp<=97 && first.last_damager==jolee.id && first.last_damage_type==4096);
  // The advanced version uses the ordered object list selected by the PC
  // script. The other two targets can be farther than 5 m from the caster.
  dummy.pose.x=2008;
  auto& second=g.entities.at(g.add(dummy));
  dummy.pose.x=2009;
  auto& third=g.entities.at(g.add(dummy));
  jolee.special_powers.push_back(4);
  int before_throw=first.hp;
  require(g.magic.cast(g,jolee.id,first.id,4));
  require(before_throw-first.hp>=3 && before_throw-first.hp<=18);
  for(auto target:{&second,&third})require(target->hp>=82 && target->hp<=97);
 }
 if(std::filesystem::exists(root/"modules"/"tat_m18ab.rim")){
  // The bounty droid's damage script calls CancelCombat on the party
  // and becomes neutral. Its normal dialogue must accept repairs now.
  Campaign g(db,load_module(root,"tat_m18ab",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  g.code="tat_m18ab";g.begin();
  auto id=g.add(g.module.spawn(ObjectKind::Creature,"vornsdroid",db.get()));
  auto& droid=g.entities.at(id);
  auto& pc=g.entities.at(g.leader);
  droid.pose={248.16f,283.3f,0};
  g.run(droid.on_spawn,id);
  pc.pose=droid.pose;pc.pose.x-=1.3f;
  g.attack(pc.id,id);
  require(pc.last_enemy==id);
  g.damage(id,droid.hp-15,pc.id);
  require(!pc.target&&!pc.last_enemy&&droid.last_damager==pc.id&&droid.faction==5);
  ncs::Call last;
  last.self=id;last.name="GetLastAttacker";last.args={ncs::Value::obj(id)};
  require(g.dispatch(last).object==pc.id);
  for(int i=0;i<20;++i)g.tick(.1f);
  require(g.interact(id));
  for(int i=0;i<30&&!g.talk.cursor.active;++i)g.tick(.1f);
  require(g.talk.cursor.active&&g.talk.data.resref=="tat18_vorndroid"&&g.faults.empty());
 }
 if(std::filesystem::exists(root/"modules"/"kas_m24aa.rim")){
  // Rulan has no direct conversation. His user-defined OnDialogue
  // checks who spoke before starting a nearby speaker's dialogue.
  Campaign g(db,load_module(root,"kas_m24aa",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  g.code="kas_m24aa";
  g.story.numbers["k_geno_rulan"]=1;
  g.begin();
  for(int i=0;i<5&&!g.find("Rulan");++i)g.tick(.1f);
  auto id=g.find("Rulan");
  require(id&&g.get(id)->conversation.empty());
  auto& pc=g.entities.at(g.leader);
  pc.pose=g.get(id)->pose;
  pc.pose.y-=1.3f;
  require(g.interact(id));
  for(int i=0;i<30&&!g.talk.cursor.active;++i)g.tick(.1f);
  require(g.talk.cursor.active&&g.talk.data.resref=="k_pkas_rulan2"&&g.faults.empty());
 }
 if(std::filesystem::exists(root/"modules"/"danm14ab.rim")){
  Campaign g(db,load_module(root,"danm14ab",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  g.code="danm14ab";
  // The scene clears four scripted droids by consecutive tag indices.
  for(int i=0;i<4;++i)g.add(g.module.spawn(ObjectKind::Creature,"pdan_mwdroid",db.get()));
  require(g.find("pdan_mwdroid",3));
  g.run("k_pdan_cut05",Campaign::area);
  require(!g.find("pdan_mwdroid")&&g.faults.empty());
 }
 if(std::filesystem::exists(root/"modules"/"ebo_m12aa.rim")){
  Campaign g(db,load_module(root,"ebo_m12aa",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  g.code="ebo_m12aa";
  g.story.numbers["ebo_gizka_plot"]=99;
  for(int i=0;i<9;++i)g.add(g.module.spawn(ObjectKind::Creature,"g_gizka016",db.get()));
  // The ship's OnModuleLoad schedules nine separate timer callbacks.
  g.begin();
  require(g.find("gizka",8));
  for(int i=0;i<4;++i)g.tick(.1f);
  require(!g.find("gizka")&&g.faults.empty());
 }
 if(std::filesystem::exists(root/"modules"/"sta_m45ac.rim")){
  Campaign g(db,load_module(root,"sta_m45ac",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  g.code="sta_m45ac";
  // The stock script calls DestroyObject and GetNextItemInInventory
  // back to back. The owner carries both bag and equipped items.
  auto owner=g.add(g.module.spawn(ObjectKind::Creature,"sta_sith1",db.get()));
  require(owner&&g.get(owner)->inventory.size()==6);
  auto items=g.get(owner)->inventory;
  g.run("sta_kill_inv",owner);
  require(g.get(owner)->inventory.empty()&&g.faults.empty());
  for(auto id:items)require(!g.get(id));
 }
 if(db->has("k_trp_generic",2010)) {
  Campaign field(db,Module{},actor,origin,"Test",looks.player(origin.profession,origin.gender));
  field.begin();
  auto& pc=field.entities.at(Campaign::player);
  pc.skills[1]=8;
  auto kit=field.add_item(pc.id,"g_i_trapkit004");
  require(use_item(field,pc.id,kit));
  auto id=field.entities.rbegin()->first;
  field.tick(.1f);
  require(field.get(id)->trap && pc.hp==pc.max_hp);
  field.get(id)->on_trap="default";
  pc.pose.x=20;
  ObjectSpawn hostile;
  hostile.faction=1;
  hostile.hp=hostile.max_hp=100;
  hostile.abilities.fill(10);
  auto foe=field.add(hostile);
  for(int i=0;i<20 && field.get(foe)->hp==100;++i)field.tick(.1f);
  require(!field.get(id)->trap && field.get(foe)->hp<100 && field.faults.empty());
  require(field.get(id)->animation==trap_motion::activate && looks.model(field,*field.get(id)).body=="v_mnfrag");
 }
 for(const std::string code:{"korr_m37aa","korr_m38aa","korr_m38ab","korr_m39aa"}){
  if(!std::filesystem::exists(root/"modules"/(code+".rim"))||!db->has("v_mndeadfall_2",2002))continue;
  // Keep the tomb's actual GIT footprints, templates and scene, without
  // the quest scripts or NPCs. Verify one-shot behavior for both models.
  auto tomb=load_module(root,code,db.get());
  Module area;area.area=tomb.area;
  for(const auto& e:tomb.objects)if(e.kind==ObjectKind::Trigger&&e.trap&&(e.trap_type==12||e.trap_type==13))
   area.objects.push_back(e);
  require(area.objects.size()==4);
  Session session;
  session.database=db;
  session.appearance=std::make_unique<Appearance>(*db);
  session.game=std::make_unique<Campaign>(db,std::move(area),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  auto& g=*session.game;
  g.begin();
  session.refresh(true);
  auto& pc=*g.get(g.leader);
  const int hp=pc.hp;
  for(auto& [id,e]:g.entities){
   if(e.kind!=ObjectKind::Trigger)continue;
   require(e.trap&&e.trap_once&&!e.trap_known&&!e.trap_disarmable&&!e.trap_detectable&&e.on_trap.empty());
   require(looks.model(g,e).body.empty());
   pc.pose=e.pose;pc.pose.x-=2;
   g.move_to(e.pose.x,e.pose.y,e.pose.z,0);
   // The native handler must have the clip lifetime before the renderer
   // creates a rig. The generic hidden-trap bound is 15 seconds.
   if(e.trap_type==12)require(e.anim_time>13.f&&e.anim_time<13.2f);
   else require(e.anim_time>9.8f&&e.anim_time<9.9f);
   session.refresh();
   require(!e.trap&&e.animation==trap_motion::activate&&!g.sound_queue.empty()&&g.sound_queue.back()=="pl_rooffall");
   auto it=std::find(session.actors.begin(),session.actors.end(),id);
   require(it!=session.actors.end());
   auto index=static_cast<std::size_t>(it-session.actors.begin());
   const auto& instance=session.geometry.instances.at(index);
   require(instance.clip=="activate"&&!instance.loop);
   require(session.specs.at(index).body==(e.trap_type==12?"v_mndeadfall_2":"v_mndeadfall_1"));
   require(session.geometry.rigs.at(index).motion->duration("activate")==e.anim_time);
   require(std::any_of(session.geometry.emitters.begin(),session.geometry.emitters.end(),[&](const auto& fx){
    return fx.object==static_cast<int>(index)&&fx.activation&&!fx.activation->empty();
   }));
   g.move_to(e.pose.x-2,e.pose.y,e.pose.z,0);
   g.move_to(e.pose.x,e.pose.y,e.pose.z,0);
  }
  require(pc.hp==hp&&g.sound_queue.size()==4&&g.faults.empty());
  require(g.missing.empty());
  for(int i=0;i<61;++i)g.tick(.25f);
  session.refresh();
  for(const auto& [id,e]:g.entities)if(e.kind==ObjectKind::Trigger)
   require(looks.model(g,e).body.empty()&&std::find(session.actors.begin(),session.actors.end(),id)==session.actors.end());
  if(code!="korr_m37aa")continue;
  // An explicit OnTrapTriggered occupies the handler slot instead of
  // also running the trap-type script. Use a stock no-op script.
  auto& customized=g.entities.at(g.find("k_kor_rockfall1"));
  customized.trap=true;customized.on_trap="k_def_disturb01";
  auto count=g.scripts_run;
  pc.pose=customized.pose;pc.pose.x-=2;
  g.move_to(customized.pose.x,customized.pose.y,customized.pose.z,0);
  require(!customized.trap&&g.scripts_run==count+1&&g.missing.empty()&&g.sound_queue.size()==5);
  // A replacement NCS wins even if its name matches the native fallback.
  g.move_to(customized.pose.x-2,customized.pose.y,customized.pose.z,0);
  customized.trap=true;customized.on_trap="default";
  g.module.files[{"k_kor_rocks01",2010}]=db->read("k_def_disturb01",2010);
  g.move_to(customized.pose.x,customized.pose.y,customized.pose.z,0);
  require(!customized.trap&&g.scripts_run==count+2&&g.missing.empty()&&g.sound_queue.size()==6);
  // An unrelated template with a missing script must still be diagnosed.
  g.move_to(customized.pose.x-2,customized.pose.y,customized.pose.z,0);
  g.module.files.erase({"k_kor_rocks01",2010});
  customized.trap=true;customized.resref="other_template";
  g.move_to(customized.pose.x,customized.pose.y,customized.pose.z,0);
  require(!customized.trap&&g.missing.at("Trap script k_kor_rocks01")==1&&g.sound_queue.size()==7);
  auto def=std::find_if(tomb.objects.begin(),tomb.objects.end(),[](const auto& e){
   return e.kind==ObjectKind::Trigger&&e.trap&&e.trap_type==1;
  });
  require(def!=tomb.objects.end());
  auto& mine=g.entities.at(g.add(*def));
  pc.pose=mine.pose;pc.pose.x-=2.5f;
  pc.skills[1]=pc.skills[3]=20;
  for(int i=0;i<4&&!mine.trap_known;++i)g.tick(.25f);
  session.refresh();
  require(mine.trap_known&&mine.animation==trap_motion::detect&&looks.model(g,mine).body=="v_mnstun");
  require(g.interact(mine.id)&&!mine.trap&&!mine.trap_known);
  session.refresh();session.pose(0);
  require(mine.animation==trap_motion::deactivate&&mine.anim_time>1.6f&&mine.anim_time<1.8f);
  for(int i=0;i<8;++i)g.tick(.25f);
  session.refresh();
  require(looks.model(g,mine).body.empty()&&pc.hp==hp&&g.faults.empty());
 }
 if(std::filesystem::exists(root/"modules"/"danm13.rim")) {
  Campaign g(db,load_module(root,"danm13",db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  auto& pc=*g.get(Campaign::player);
  const auto shop=g.find("dan_general");
  auto* merchant=g.get(shop);
  require(merchant && merchant->kind==ObjectKind::Store);
  auto stock=g.owned(shop,"g_i_medeqpmnt01");
  require(stock && g.get(stock)->infinite && price(*merchant,*g.get(stock),true)==40);
  require(!trade(g,shop,stock,true));
  pc.credits=500;
  require(trade(g,shop,stock,true) && pc.credits==460);
  auto pack=g.owned(pc.id,"g_i_medeqpmnt01");
  require(pack && pack!=stock && !g.get(pack)->infinite && g.get(stock)->infinite);
  require(item_power(*g.get(pack))==64 && !hostile_item(*g.get(pack)));
  require(price(*merchant,*g.get(pack),false)==10);
  g.get(pack)->item.plot=true;
  require(!trade(g,shop,pack,false));
  g.get(pack)->item.plot=false;
  require(trade(g,shop,pack,false) && pc.credits==470 && g.get(pack)->owner==shop);
  require(trade(g,shop,pack,true) && pc.credits==430 && g.get(pack)->owner==pc.id);
  pc.hp=1;
  require(use_item(g,pc.id,pack) && !g.get(pack));
  for(int i=0;i<10 && pc.hp==1;++i)g.tick(.1f);
  require(pc.hp>1 && pc.hp<=pc.max_hp && g.faults.empty());
  auto shield=g.add_item(pc.id,"g_i_frarmbnds01");
  require(shield && !use_item(g,pc.id,shield));
  g.equip(pc.id,shield,g.gear.slot(pc,*g.get(shield)));
  require(g.get(shield)->equipped && use_item(g,pc.id,shield) && g.get(shield)->item.charges==4);
  auto grenade=g.add_item(pc.id,"g_w_fraggren01",2);
  require(grenade && hostile_item(*g.get(grenade)) && !use_item(g,pc.id,grenade));
  require(trade(g,shop,grenade,false) && pc.credits==455 && g.get(grenade)->item.stack==1);
  auto kit=g.add_item(pc.id,"g_i_trapkit001");
  require(kit && !use_item(g,pc.id,kit) && g.get(kit));
  pc.skills[1]=4;
  require(use_item(g,pc.id,kit) && !g.get(kit));
  auto& placed=g.entities.rbegin()->second;
  require(placed.trap && placed.trap_known && placed.last_user==pc.id && !placed.owner);
  require(placed.contains(pc.pose.x,pc.pose.y) && placed.trap_type==0 && placed.trap_once);
 }
 {
  Campaign g(db,load_module(root,"manm28aa",db.get()),actor,origin,"Tester",looks.player(origin.profession,origin.gender));
  auto& pc=g.entities.at(g.player);
  Id device=0;
  for(auto& [id,e]:g.entities)if(e.resref=="man28_sonic"&&e.owner){device=id;break;}
  require(device && item_power(*g.get(device))==68);
  g.transfer(device,pc.id);
  g.enter_module(load_module(root,"manm28ab",db.get()),"manm28ab","from28aw");
  auto shark=g.get(g.find("man28_firixa"));
  auto distant=g.get(g.find("man28_firixa07"));
  require(shark&&distant&&!shark->dying&&!distant->dying);
  pc.pose=shark->pose;
  require(!g.get(device)->equipped && use_item(g,pc.id,device));
  require(shark->dying && !distant->dying && g.get(device));
  pc.pose=distant->pose;
  require(use_item(g,pc.id,device) && distant->dying && g.get(device));
 }
 {
  // On the final beach the scene owner dismisses its own copy, then
  // sends the party to the ship. The rest of its script must still run.
  Campaign g(db,load_module(root,"unk_m41aa",db.get()),actor,origin,"Tester",looks.player(origin.profession,origin.gender));
  g.code="unk_m41aa";
  ObjectSpawn extra;extra.kind=ObjectKind::Creature;extra.tag="Carth";
  auto carth=g.add(extra);
  require(g.find("carth")==carth);
  g.run("k_punk_finale04",carth,{g.player});
  require(!g.get(carth)&&g.transition.module=="ebo_m41aa"&&g.faults.empty());
 }
 {
  // On a fresh arrival the patrolling guards should engage the player.
  // Scripted walking commands do not count as user combat orders.
  Campaign patrol(db,load_module(root,"unk_m44ab",db.get()),actor,origin,"Tester",looks.player(origin.profession,origin.gender));
  patrol.code="unk_m44ab";
  bool attacked=false;
  patrol.attack_event=[&](k1::Id from,k1::Id to,int,bool,bool){
      auto e=patrol.get(from);
      if(e&&e->tag=="unk44GuardDroid"&&to==patrol.player)attacked=true;
  };
  patrol.begin();
  for(int i=0;i<120&&!attacked;++i)patrol.tick(.05f);
  require(attacked&&patrol.faults.empty());
 }
 {
  // A pressure plate opens the catacomb door without clearing its lock.
  // Manual interaction before solving must leave that same door closed.
  Campaign g(db,load_module(root,"unk_m44ab",db.get()),actor,origin,"Tester",looks.player(origin.profession,origin.gender));
  g.code="unk_m44ab";
  // Test the puzzle in a cleared chamber. Guard AI otherwise pulls
  // the character off a tile between the scripted input samples.
  for(auto& [id,e]:g.entities)if(id!=g.player&&e.kind==ObjectKind::Creature&&
     e.tag=="unk44GuardDroid")e.active=false;
  g.begin();
  auto door=g.get(g.find("unk44_massdoor"));
  require(door&&door->locked&&!door->open);
  g.interact(door->id);
  for(int i=0;i<40;++i){
      if(g.talk.cursor.active&&!g.talk.paused)g.reply(0);
      g.tick(.05f);
  }
  require(!door->open&&!g.story.flags["unk_tiles"]);
  for(int i:{7,4,1,4,5,6,9,6,3}){
      auto pad=g.get(g.find("kFloorPanel0"+std::to_string(i)));
      require(pad&&!pad->polygon.empty());
      float x=0,y=0,z=0;
      for(auto& v:pad->polygon){x+=v.x;y+=v.y;z+=v.z;}
      float n=static_cast<float>(pad->polygon.size());
      g.move_to(x/n,y/n,z/n,0);
      for(int step=0;step<10;++step)g.tick(.05f);
  }
  require(!g.get(g.player)->dying&&g.story.flags["unk_tiles"]&&door->open&&!g.talk.cursor.active);
  g.interact(door->id);
  require(door->open);
 }
 {
  // A direct click on the map misses the separate approach trigger used
  // by both return airlocks. Exercise its scene and the real door script.
  Campaign g(db,load_module(root,"manm28ad",db.get()),actor,origin,"Tester",looks.player(origin.profession,origin.gender));
  g.code="manm28ad";
  g.story.numbers["k_star_map"]=10;
  g.story.numbers["man_planet_plot"]=3;
  g.begin();
  auto gate=g.get(g.find("demo_trig_sm"));
  require(gate&&!gate->polygon.empty());
  float x=0,y=0,z=0;
  for(auto& v:gate->polygon){x+=v.x;y+=v.y;z+=v.z;}
  auto count=static_cast<float>(gate->polygon.size());
  g.move_to(x/count,y/count,z/count,0);
  for(int i=0;i<1200&&!g.story.flags["k_star_map_manaan"];++i){
      if(g.talk.cursor.active&&!g.talk.paused)g.reply(0);
      g.tick(.05f);
  }
  require(g.story.flags["man_starmap_found"]&&g.story.flags["k_star_map_manaan"]&&
          g.story.numbers["k_star_map"]==20);
  for(int i=0;i<80;++i){
      if(g.talk.cursor.active&&!g.talk.paused)g.reply(0);
      g.tick(.05f);
  }
  Id shortcut=0;
  for(auto& [id,e]:g.entities)if(e.linked_module=="manm28aa")shortcut=id;
  require(shortcut&&g.get(shortcut)->locked&&!g.bashable(shortcut));
  g.interact(shortcut);
  for(int i=0;i<40&&g.transition.module.empty();++i)g.tick(.05f);
  require(g.transition.module=="manm28aa"&&g.story.flags["man_shortcut"]);
 }
 for(auto& f:std::filesystem::directory_iterator(root/"modules")) {
  auto name=f.path().stem().string(), ext=f.path().extension().string();
  if ((ext!=".rim" && ext!=".RIM") ||
      (name.size()>=2 && (name.substr(name.size()-2)=="_s" || name.substr(name.size()-2)=="_S"))) continue;
  Campaign g(db,load_module(root,name,db.get()),actor,origin,"Test",looks.player(origin.profession,origin.gender));
  ++modules;
  for(auto& [id,e]:g.entities) {
   if(id<=3 || e.owner)continue;
   if(e.kind==ObjectKind::Creature || e.kind==ObjectKind::Door ||
      e.kind==ObjectKind::Item || (e.kind==ObjectKind::Placeable && e.appearance)) {
    require(!looks.model(g,e).body.empty());
    ++placed;
   }
  }
  auto inspect=[&](ObjectSpawn npc) {
   const auto id=g.add(std::move(npc));
   const auto& e=g.entities.at(id);
   ++templates;
   if(!looks.model(g,e).body.empty())++resolved;
   else require(e.resref=="c_sebulba"); // unused legacy asset, no PC model
  };
  for(auto& [key,bytes]:g.module.files)
   if(key.second==2027)inspect(g.module.spawn(ObjectKind::Creature,key.first));
  if(modules==1)for(auto& ref:db->names(2027))inspect(Module{}.spawn(ObjectKind::Creature,ref,db.get()));
 }
 if(modules==117)require(placed==5385 && templates==1958 && resolved==1957);
}
