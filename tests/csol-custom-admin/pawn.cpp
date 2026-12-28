// SPDX-License-Identifier: GPL-3.0-or-later
// Reuse the established AMX host/menu primitives; execute the actual freshly
// compiled .sma. Settings/file/auth providers remain controlled native edges.
#define main legacy_scenario_admin_fixture_main
#include "../csol-scenario-admin/pawn.cpp"
#undef main
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace custom_menu_test
{
struct Field { std::string key, comment; int type; float value, minimum, maximum; int nextMap{}, available{1}; };
struct State : Context
{
    int ballotState{-1};
    int userid{71}, revision{5}, status{2}, busy{}, edits{}, editIndex{-1}, expectedUserid{}, expectedRevision{};
    bool settingsAvailable{true}, immediateSaved{};
    float editValue{};
    std::array<float, 4> blindBoxCvars{0, 3000, 6000, 16000};
    std::array<float, 3> nightEquipmentCvars{0, 1500, 300};
    std::array<float, 2> ammoRefillCvars{0, 2000};
    float lootCoinsEnabled{};
    std::string coinBalance;
    std::string error;
    std::vector<Field> fields{{"kick", "踢击开关，可反复修改。",0,1,0,1},
        {"midday_seconds","正午持续秒数。",1,180,1,86400,1},
        {"dusk_speed_multiplier","黄昏移速自定义倍率。",2,1.05f,.001f,1000,1},
        {"sprint_maximum","未知原体力，不提供猜测默认。",2,0,.001f,1000000,1,0}};
    std::vector<std::string> notices, commands;
    std::vector<std::string> consoleLines;
    std::map<int,std::map<int,std::string>> menuNames;
    std::map<int, std::string> menuRegistrationTitles;
    struct Dispatch {int player;std::string command,arg1,arg2;bool menuDestroyed;};
    std::vector<Dispatch> engineCommands;
    std::map<int,std::string> tasks;
    void Finish(bool success)
    {
        busy=0;status=success?2:-1;
        if(success){++revision;fields.at(editIndex).value=editValue;fields.at(editIndex).available=1;}
        else error="controlled disk failure";
    }
};
State* state{};
cell AMX_NATIVE_CALL BallotStateId(AMX* amx, cell* p)
{
    return Read(amx, p[1]) == "csol_difficulty_ballot_map" && state->ballotState >= 0 ? 1 : -1;
}
cell AMX_NATIVE_CALL BallotState(AMX*, cell*) { return state->ballotState; }
cell AMX_NATIVE_CALL Absent(AMX*, cell*) { return -1; }
cell AMX_NATIVE_CALL Userid(AMX*,cell*){return state->userid;}
cell AMX_NATIVE_CALL CustomCvarPointer(AMX* amx, cell* params)
{
    const auto name = Read(amx, params[1]);
    if (name == "csol_custom_blind_box") return 3;
    if (name == "csol_custom_blind_box_price_1") return 4;
    if (name == "csol_custom_blind_box_price_2") return 5;
    if (name == "csol_custom_blind_box_price_3") return 6;
    if (name == "csol_custom_night_equipment") return 7;
    if (name == "csol_custom_night_lantern_price") return 8;
    if (name == "csol_custom_night_flare_price") return 9;
    if (name == "csol_custom_ammo_refill") return 10;
    if (name == "csol_custom_ammo_refill_price") return 11;
    if (name == "csol_custom_loot_coins") return 16;
    return Pointer(amx, params);
}
cell AMX_NATIVE_CALL CvarFloat(AMX*, cell* params)
{
    const cell id = params[1];
    if (id == 16) return std::bit_cast<cell>(state->lootCoinsEnabled);
    if (id >= 10) return std::bit_cast<cell>(state->ammoRefillCvars.at(id - 10));
    return std::bit_cast<cell>(id >= 7 ? state->nightEquipmentCvars.at(id - 7) : state->blindBoxCvars.at(id - 3));
}
cell AMX_NATIVE_CALL ParsePurchaseOffer(AMX* amx, cell* params)
{
    if (params[0] != 5 * sizeof(cell))
        throw std::runtime_error("expected two output buffers for a purchase offer");
    std::istringstream input(Read(amx, params[1]));
    std::string token;
    cell count{};
    for (int arg = 2; arg <= 4 && input >> token; arg += 2)
    {
        Write(amx, params[arg], token, *Addr(amx, params[arg + 1]));
        ++count;
    }
    return count;
}
cell AMX_NATIVE_CALL Notice(AMX* amx,cell* p)
{
    auto text=Read(amx,p[3]);int argument=4;
    for(auto at=text.find("%s");at!=text.npos&&argument<=p[0]/cell(sizeof(cell));at=text.find("%s",at))
    {const auto value=Read(amx,p[argument++]);text.replace(at,2,value);at+=value.size();}
    state->notices.push_back(std::move(text));return 1;
}
cell AMX_NATIVE_CALL Command(AMX* amx,cell* p){state->commands.push_back(Read(amx,p[2]));return 1;}
cell AMX_NATIVE_CALL ConsoleNotice(AMX* amx,cell* p)
{
    auto text=Read(amx,p[2]);int argument=3;
    for(auto at=text.find("%s");at!=text.npos&&argument<=p[0]/cell(sizeof(cell));at=text.find("%s",at))
    {const auto value=Read(amx,p[argument++]);text.replace(at,2,value);at+=value.size();}
    state->consoleLines.push_back(std::move(text));return 1;
}
cell AMX_NATIVE_CALL Clamp(AMX*,cell* p){return std::clamp(p[1],p[2],p[3]);}
cell AMX_NATIVE_CALL Minimum(AMX*,cell* p){return std::min(p[1],p[2]);}
cell AMX_NATIVE_CALL Create(AMX* amx, cell* params)
{
    const cell handle = MenuCreate(amx, params);
    state->menuRegistrationTitles.emplace(handle, state->menus.at(handle).title);
    return handle;
}
cell AMX_NATIVE_CALL Property(AMX* amx,cell* p)
{
    if(p[2]>=2&&p[2]<=4)state->menuNames[p[1]][p[2]]=Read(amx,p[3]);
    if (p[2] == 5) state->menus.at(p[1]).title = Read(amx, p[3]); // MPROP_TITLE
    return MenuProperty(amx,p);
}
cell AMX_NATIVE_CALL CoinBalance(AMX* amx, cell* params)
{
    if (state->coinBalance.empty()) return 0;
    Write(amx, params[2], state->coinBalance, params[3]);
    return 1;
}
cell AMX_NATIVE_CALL EngineCommand(AMX* amx,cell* p)
{
    state->engineCommands.push_back({p[1],Read(amx,p[2]),Read(amx,p[3]),Read(amx,p[4]),
        state->menus.at(state->shown).destroyed});return 1;
}
cell AMX_NATIVE_CALL Task(AMX* amx,cell* p){state->tasks[p[3]]=Read(amx,p[2]);return 1;}
cell AMX_NATIVE_CALL RemoveTask(AMX*,cell* p){return static_cast<cell>(state->tasks.erase(p[1]));}
cell AMX_NATIVE_CALL Float(AMX*,cell* p){return std::bit_cast<cell>(static_cast<float>(p[1]));}
cell AMX_NATIVE_CALL FloatRound(AMX*,cell* p){return static_cast<cell>(std::lround(std::bit_cast<float>(p[1])));}
cell AMX_NATIVE_CALL FloatString(AMX* amx,cell* p){return std::bit_cast<cell>(std::strtof(Read(amx,p[1]).c_str(),nullptr));}
cell AMX_NATIVE_CALL FloatCmp(AMX*,cell* p){const float a=std::bit_cast<float>(p[1]),b=std::bit_cast<float>(p[2]);return a<b?-1:a>b?1:0;}
cell AMX_NATIVE_CALL FloatAdd(AMX*,cell* p){return std::bit_cast<cell>(std::bit_cast<float>(p[1])+std::bit_cast<float>(p[2]));}
cell AMX_NATIVE_CALL FloatSub(AMX*,cell* p){return std::bit_cast<cell>(std::bit_cast<float>(p[1])-std::bit_cast<float>(p[2]));}
cell AMX_NATIVE_CALL FloatMul(AMX*,cell* p){return std::bit_cast<cell>(std::bit_cast<float>(p[1])*std::bit_cast<float>(p[2]));}
cell AMX_NATIVE_CALL FloatDiv(AMX*,cell* p){return std::bit_cast<cell>(std::bit_cast<float>(p[1])/std::bit_cast<float>(p[2]));}
cell AMX_NATIVE_CALL Args(AMX* amx,cell* p)
{std::string value;for(std::size_t i=1;i<state->args.size();++i){if(i>1)value+=' ';value+=state->args[i];}return Write(amx,p[1],value,p[2]);}
cell AMX_NATIVE_CALL Quotes(AMX* amx,cell* p)
{auto text=Read(amx,p[1]);if(text.size()>=2&&text.front()=='"'&&text.back()=='"')text=text.substr(1,text.size()-2);return Write(amx,p[1],text,int(text.size()));}
cell AMX_NATIVE_CALL Trim(AMX* amx,cell* p)
{auto text=Read(amx,p[1]);auto first=text.find_first_not_of(" \t\r\n"),last=text.find_last_not_of(" \t\r\n");text=first==text.npos?std::string{}:text.substr(first,last-first+1);return Write(amx,p[1],text,int(text.size()));}
cell AMX_NATIVE_CALL Format(AMX* amx,cell* p)
{
    const auto format=Read(amx,p[3]);std::string output;int argument=4;
    for(std::size_t i=0;i<format.size();++i)
    {
        if(format[i]!='%'){output+=format[i];continue;}
        const auto start=i++;
        if(i==format.size())throw std::runtime_error("bad format");
        if(format[i]=='%'){output+='%';continue;}
        while(i<format.size()&&(format[i]=='.'||(format[i]>='0'&&format[i]<='9')))++i;
        if(i==format.size())throw std::runtime_error("bad format specifier");
        const auto token=format.substr(start,i-start+1);char buffer[256]{};
        if(format[i]=='s')output+=Read(amx,p[argument++]);
        else if(format[i]=='d'){std::snprintf(buffer,sizeof(buffer),token.c_str(),int(*Addr(amx,p[argument++])));output+=buffer;}
        else if(format[i]=='f'){std::snprintf(buffer,sizeof(buffer),token.c_str(),double(std::bit_cast<float>(*Addr(amx,p[argument++]))));output+=buffer;}
        else throw std::runtime_error("unexpected tested format");
    }
    return Write(amx,p[1],output,p[2]);
}
cell AMX_NATIVE_CALL Info(AMX* amx,cell* p)
{
    if(!state->settingsAvailable)return 0;
    *Addr(amx,p[1])=state->revision;*Addr(amx,p[2])=static_cast<cell>(state->fields.size());
    *Addr(amx,p[3])=state->busy;*Addr(amx,p[4])=state->status;Write(amx,p[5],state->error,p[6]);return 1;
}
cell AMX_NATIVE_CALL Entry(AMX* amx,cell* p)
{
    if(p[1]<0||p[1]>=static_cast<int>(state->fields.size()))return 0;const auto& f=state->fields[p[1]];
    Write(amx,p[2],f.key,p[3]);Write(amx,p[4],f.comment,p[5]);*Addr(amx,p[6])=f.type;
    *Addr(amx,p[7])=std::bit_cast<cell>(f.value);*Addr(amx,p[8])=std::bit_cast<cell>(f.minimum);
    *Addr(amx,p[9])=std::bit_cast<cell>(f.maximum);*Addr(amx,p[10])=f.nextMap;*Addr(amx,p[11])=f.available;return 1;
}
cell AMX_NATIVE_CALL Edit(AMX*,cell* p)
{
    ++state->edits;state->expectedUserid=p[2];state->expectedRevision=p[3];state->editIndex=p[4];
    state->editValue=std::bit_cast<float>(p[5]);
    if(!state->connected||!(state->flags&AdminCfg)||p[2]!=state->userid)return -4;
    if(p[3]!=state->revision)return -2;if(state->busy)return -3;
    state->busy=1;state->status=1;
    if(state->immediateSaved){state->Finish(true);return 2;}
    return 1;
}
const AMX_NATIVE_INFO overrides[]{
    {"get_xvar_id",BallotStateId},{"get_xvar_num",BallotState},{"is_plugin_loaded",Absent},
    {"amxclient_cmd",EngineCommand},
    {"get_user_userid",Userid},{"client_print",Notice},{"console_print",ConsoleNotice},{"min",Minimum},{"clamp",Clamp},
    {"get_cvar_pointer",CustomCvarPointer},{"get_pcvar_float",CvarFloat},
    {"menu_create",Create},{"csol_scenario_coin_balance",CoinBalance},
    {"menu_setprop",Property},{"client_cmd",Command},{"engclient_cmd",EngineCommand},{"formatex",Format},
    {"set_task",Task},{"remove_task",RemoveTask},{"float",Float},{"floatround",FloatRound},{"str_to_float",FloatString},
    {"floatcmp",FloatCmp},{"floatadd",FloatAdd},{"floatsub",FloatSub},{"floatmul",FloatMul},{"floatdiv",FloatDiv},
    {"read_args",Args},{"remove_quotes",Quotes},{"trim",Trim},{"parse",ParsePurchaseOffer},
    {"csol_admin_weapon_api_version",One},{"csol_custom_api_version",One},{"csol_custom_info",Info},{"csol_custom_read",Entry},{"csol_custom_edit",Edit},
    {nullptr,nullptr}};
struct VM
{
    State s;std::vector<unsigned char> memory=bytecode;AMX amx{};
    VM()
    {
        context=&s;state=&s;const auto* header=reinterpret_cast<const AMX_HEADER*>(memory.data());
        memory.resize(std::max(memory.size(),std::size_t(header->stp)));
        if(amx_Init(&amx,memory.data()))throw std::runtime_error("AMX init");
        std::map<std::string,AMX_NATIVE> entries;
        for(auto* p=natives;p->name;++p)entries[p->name]=p->func;
        for(auto* p=overrides;p->name;++p)entries[p->name]=p->func;
        std::vector<AMX_NATIVE_INFO> registration;
        for(const auto& [name,function]:entries)registration.push_back({name.c_str(),function});
        registration.push_back({nullptr,nullptr});amx_Register(&amx,registration.data(),-1);
        int count{};amx_NumNatives(&amx,&count);
        for(int i=0;i<count;++i){char name[128]{};amx_GetNative(&amx,i,name);AMX_NATIVE_INFO row[2]{{name,Reject},{nullptr,nullptr}};amx_Register(&amx,row,-1);}
        if(amx_Register(&amx,nullptr,0))throw std::runtime_error("AMX natives");
        Call("plugin_init");
    }
    ~VM(){Call("plugin_end");amx_Cleanup(&amx);state=nullptr;context=nullptr;}
    cell Call(const char* name,std::initializer_list<cell> arguments={})
    {
        context=&s;state=&s;int index{};if(amx_FindPublic(&amx,name,&index))throw std::runtime_error(std::string("missing public ")+name);
        for(auto it=std::rbegin(arguments);it!=std::rend(arguments);++it)amx_Push(&amx,*it);
        cell result{};const int error=amx_Exec(&amx,&result,index);
        if(error)throw std::runtime_error(std::string(name)+" AMX error "+std::to_string(error));return result;
    }
    int Management(){s.args={"amx_scenario_menu"};Call("CommandMenu",{1,AdminCfg,1});return s.shown;}
    int Settings(){int menu=Management();Call("FinishMenuHandler",{1,menu,8});return s.shown;}
    void Choose(int index){int menu=Settings();Call("CustomSettingsHandler",{1,menu,index});}
    void Prompt(int index){Choose(index);const int menu=s.shown;Call("CustomEntryHandler",{1,menu,0});}
    void Input(std::string value){s.args={"csol_custom_value",std::move(value)};Call("CommandCustomValue",{1});}
    void Poll(){Call("PollCustomSave",{27401});}
    bool NoticeContains(std::string_view text)const{return std::any_of(s.notices.begin(),s.notices.end(),[&](const auto& notice){return notice.find(text)!=notice.npos;});}
};
void RootCases()
{
    {
        VM v;
        v.s.active=0; v.s.maximum=0; v.s.pending=0; v.s.ballotState=0;
        v.Call("plugin_cfg");
        v.Call("CommandChooseTeam", {1});
        const int root = v.s.shown;
        Check(v.s.menus.at(root).items.size()==2, "classic room hides only the grade ballot");
        v.Call("PlayerMenuHandler", {1,root,0});
        Check(v.s.menus.at(v.s.shown).items.front().first.find("升级生命")!=std::string::npos,
            "classic shop announces cash upgrades");
        v.Call("CommandChooseTeam", {1});
        v.Call("PlayerMenuHandler", {1,v.s.shown,1});
        const int admin = v.s.shown;
        Check(v.s.menus.at(admin).items[4].first.find("经典难度")!=std::string::npos,
            "administrator sees the fixed map profile");
        v.Call("FinishMenuHandler", {1,admin,4});
        Check(!v.s.requests && v.s.menus.at(v.s.shown).handler=="FinishMenuHandler",
            "classic grade action cannot open modern selector");
        v.Call("FinishMenuHandler", {1,v.s.shown,5});
        Check(v.s.replays==1 && v.s.replayMaps==std::vector<int>{98},
            "the fixed profile retains the map ID for replay");
    }
    for (int invalid=0; invalid<3; ++invalid)
    {
        VM v;
        v.s.active=invalid==0; v.s.maximum=0; v.s.pending=invalid==1;
        if (invalid==2) v.s.map=0;
        v.Call("CommandReplay",{0,AdminCfg,1});
        Check(v.s.replayRequests==0,"partial zero-grade snapshots cannot be replayed");
    }
    for (bool admin : {false, true})
    {
        VM v;
        if (!admin) v.s.flags = 0;
        v.s.ballotState = 0;
        v.Call("plugin_cfg");
        v.Call("CommandChooseTeam", {1});
        const int menu = v.s.shown;
        const auto& items = v.s.menus.at(menu).items;
        Check(items.size() == (admin ? 3u : 2u) && items.back().first == "发起难度投票",
            "installed ballot appears for players and administrators");
        v.Call("PlayerMenuHandler", {1, menu, static_cast<cell>(items.size() - 1)});
        Check(v.s.engineCommands.size() == 1 && v.s.engineCommands.back().command == "csol_difficulty_vote" &&
            v.s.engineCommands.back().menuDestroyed, "M dispatches after retiring the source menu");
        v.s.ballotState = 98;
        Check(v.Call("CommandChooseTeam", {1}) == 1 && v.s.shown == menu,
            "M cannot replace a ballot between selecting a number and the next redraw");
    }
    {
        VM v;
        v.s.lootCoinsEnabled = 1;
        for (const std::string_view balance : {"", "0", "7", "9000000000000000"})
        {
            v.s.coinBalance = balance;
            v.Call("CommandChooseTeam", {1});
            const auto menu = v.s.shown;
            Check(v.s.menuRegistrationTitles.at(menu) == "大灾变\n玩家功能",
                "coin balance changes do not register new AMXX menu IDs");
            const auto title = balance.empty() ? "大灾变    金币余额读取中\n" : "大灾变    战利品金币  " + std::string(balance) + "\n";
            Check(v.s.menus.at(menu).title == title, "M renders the current balance or its loading state");
        }
    }
    for(bool admin:{false,true})
    {
        VM v;if(!admin)v.s.flags=0;
        Check(v.Call("CommandChooseTeam",{1})==1,"joined Scenario M is handled by genuine root homepage");
        const int root=v.s.shown;const auto& menu=v.s.menus.at(root);
        Check(menu.handler=="PlayerMenuHandler"&&menu.items.size()==(admin?2u:1u),"ordinary root hides administrator branch");
        Check(menu.items[0]==std::pair<std::string,std::string>{"购买系统","0"},"root item1 is real purchase system");
        if(admin)Check(menu.items[1]==std::pair<std::string,std::string>{"管理员菜单","2"},"root item2 preserves explicit admin data identity");
        Check(std::none_of(menu.items.begin(),menu.items.end(),[](const auto& item)
            {return item.first.find("盲盒")!=std::string::npos||item.first.find("熟练度")!=std::string::npos||item.first.find("就绪")!=std::string::npos;}),
            "root contains no unavailable feature or implementation-status labels");
        v.Call("PlayerMenuHandler",{1,root,0});
        const int purchase = v.s.shown;
        Check(v.s.menus.at(root).destroyed && v.s.engineCommands.empty() &&
            v.s.menus.at(purchase).items.size() == 2, "weapon shop and mystery box remain when optional services are disabled");
        v.Call("PurchaseMenuHandler", {1, purchase, 2});
        Check(v.s.engineCommands.empty(), "an absent ordinary purchase entry cannot dispatch buy");
        Check(v.s.commands.empty()&&v.s.edits==0&&v.s.requests==0&&v.s.replays==0&&v.s.votes==0,
            "purchase root cannot mutate saved settings or submit administrative actions");
        v.Call("PlayerMenuHandler",{1,root,0});Check(v.s.engineCommands.empty(),"late duplicate root selection cannot buy again");
    }
    {VM v;v.Call("CommandChooseTeam",{1});const int root=v.s.shown;v.Call("PlayerMenuHandler",{1,root,1});
        const auto& menu=v.s.menus.at(v.s.shown);
        Check(menu.handler=="FinishMenuHandler" && menu.items.size()==10 && menu.items.back().second=="weapon_give",
            "the management menu retains the original actions, settings and grant");
        Check(menu.items[5].first.find("立即重玩")!=std::string::npos&&menu.items[7].first.find("立即发起选图投票")!=std::string::npos&&
            menu.items[8].first.find("持久玩法设置")!=std::string::npos,"admin legacy replay/vote and persistent settings stay in place");}
    for(int variant=0;variant<5;++variant)
    {VM v;v.Call("CommandChooseTeam",{1});const int root=v.s.shown;
        if(variant==0)v.s.userid++;else if(variant==1)v.s.mode=1;else if(variant==2)v.s.connected=false;else if(variant==3)v.s.joining=1;
        else v.s.onDestroy=[&]{v.s.userid++;};
        v.Call("PlayerMenuHandler",{1,root,0});v.s.onDestroy={};
        Check(v.s.engineCommands.empty(),"stale userid/mode/connection/join state and synchronous menu retirement block purchase");}
    {VM v;v.Call("CommandChooseTeam",{1});const int root=v.s.shown;v.s.flags=0;v.Call("PlayerMenuHandler",{1,root,1});
        Check(v.s.shown==root&&v.s.menus.at(root).destroyed&&v.s.engineCommands.empty(),"admin item rechecks revoked ADMIN_CFG at submission");}
    {VM v;v.s.flags=0;v.Call("CommandChooseTeam",{1});const int root=v.s.shown;v.Call("PlayerMenuHandler",{1,root,1});
        Check(v.s.shown==root&&v.s.menus.at(root).destroyed&&v.s.engineCommands.empty(),"ordinary player forged absent admin index cannot enter management");}
    for(int variant=0;variant<3;++variant)
    {VM v;if(variant==0)v.s.joining=1;else if(variant==1)v.s.mode=1;else v.s.connected=false;
        Check(v.Call("CommandChooseTeam",{1})==0&&v.s.shown==-1,"initial selection other modes and disconnect preserve native M");}
    {VM v;v.Call("CommandChooseTeam",{1});const int old=v.s.shown;v.Call("CommandChooseTeam",{1});const int fresh=v.s.shown;
        const auto destroys=v.s.destroys;v.Call("PlayerMenuHandler",{1,old,0});
        Check(v.s.engineCommands.empty()&&v.s.shown==fresh&&v.s.destroys==destroys,"old root handler cannot close newer root or dispatch a command");}
    for (int item : {0, 1})
    for (int variant : {0, 1, 2})
    {
        VM v;
        v.s.flags = 0;
        v.s.blindBoxCvars[0] = variant ? 1.0f : 0.0f;
        if (variant == 2) v.s.blindBoxCvars[1] = v.s.blindBoxCvars[2];
        v.s.lootCoinsEnabled = 1;
        v.s.coinBalance = item ? "200" : "0";
        v.Call("CommandChooseTeam", {1});
        v.Call("PlayerMenuHandler", {1, v.s.shown, 0});
        const int purchase = v.s.shown;
        const auto& menu = v.s.menus.at(purchase);
        Check(v.s.menuRegistrationTitles.at(purchase) == "大灾变\n购买系统" &&
            menu.title == "\n大灾变    购买系统", "the displayed purchase title keeps a stable menu registration");
        Check(menu.handler == "PurchaseMenuHandler" && menu.items.size() == 2 &&
            menu.items.at(0).first == "武器商店（购买区内按难度解锁 CSOL 枪械）" &&
            menu.items.at(1).first == "神秘盲盒  200 战利品金币（奖池暂未开放）" && v.s.engineCommands.empty(),
            "only the new offers appear regardless of legacy switch and price order");
        v.Call("PurchaseMenuHandler", {1, purchase, item});
        const auto& command = v.s.engineCommands.at(0);
        Check(command.player == 1 && command.command == (item ? "csol_mystery_box" : "csol_weapon_shop") &&
            command.arg1.empty() && command.arg2.empty() && command.menuDestroyed && !v.s.edits,
            "the selection dispatches one command without a legacy price or category");
        v.Call("PurchaseMenuHandler", {1, purchase, item});
        Check(v.s.engineCommands.size() == 1, "a duplicate menu callback cannot buy twice");
    }
    for (int variant : {0, 1, 2, 3})
    {
        VM v;
        v.Call("CommandChooseTeam", {1});
        v.Call("PlayerMenuHandler", {1, v.s.shown, 0});
        const int menu = v.s.shown;
        if (variant == 0) ++v.s.userid;
        if (variant == 1) v.s.joining = 1;
        if (variant == 2) v.s.mode = 1;
        if (variant == 3) v.s.connected = false;
        v.Call("PurchaseMenuHandler", {1, menu, 1});
        Check(v.s.menus.at(menu).destroyed && v.s.engineCommands.empty(),
            "a stale mystery selection cannot submit on a changed player or mode");
    }
    for (int item : {2, -3})
    {
        VM v;
        v.s.flags = 0;
        v.s.blindBoxCvars[0] = 1;
        v.s.nightEquipmentCvars[0] = 1;
        v.s.ammoRefillCvars[0] = 1;
        v.Call("CommandChooseTeam", {1});
        v.Call("PlayerMenuHandler", {1, v.s.shown, 0});
        const int purchase = v.s.shown;
        const auto& menu = v.s.menus.at(purchase);
        Check(menu.items.size() == 4 && menu.perPage == 0 && menu.exitMode == 2 &&
            v.s.menuNames.at(purchase).at(4) == "关闭" &&
            menu.items.at(2).first == "补满主副武器弹药  $2000" &&
            menu.items.at(3).first == "夜晚照明装备",
            "all four entries and the forced close action share one purchase page");
        v.s.ammoRefillCvars[1] = 2500;
        v.Call("PurchaseMenuHandler", {1, purchase, item});
        if (item >= 0)
        {
            const auto& command = v.s.engineCommands.at(0);
            Check(command.command == "csol_ammo_refill" && command.arg1 == "2000" &&
                command.arg2.empty() && command.menuDestroyed, "the refill passes exactly the displayed quote");
            v.Call("PurchaseMenuHandler", {1, purchase, item});
            Check(v.s.engineCommands.size() == 1, "a retired ammo offer cannot submit twice");
        }
        else
            Check(menu.destroyed && v.s.engineCommands.empty(), "close ends the menu without buying anything");
    }
    for (int item = 0; item < 3; ++item)
    {
        VM v;
        v.s.flags = 0;
        v.s.blindBoxCvars[0] = 1;
        v.s.nightEquipmentCvars[0] = 1;
        v.Call("CommandChooseTeam", {1});
        v.Call("PlayerMenuHandler", {1, v.s.shown, 0});
        const int purchase = v.s.shown;
        Check(v.s.menus.at(purchase).items.at(2).first == "夜晚照明装备", "the ordinary player can open the lighting shop");
        v.Call("PurchaseMenuHandler", {1, purchase, 2});
        const int lighting = v.s.shown;
        const auto& menu = v.s.menus.at(lighting);
        Check(menu.items.size() == 3 && menu.items.at(0).first == "提灯  $1500" &&
            menu.items.at(1).first == "照明弹  $300" && v.s.engineCommands.empty(), "the lighting menu displays both configured prices");
        v.s.nightEquipmentCvars[2] = 350;
        v.Call("PurchaseMenuHandler", {1, lighting, item});
        if (item < 2)
        {
            const auto& command = v.s.engineCommands.at(0);
            Check(command.command == "csol_light" && command.arg1 == (item == 0 ? "cof_lantern" : "cof_flare") &&
                command.arg2 == (item == 0 ? "1500" : "300") && command.menuDestroyed,
                "the lighting menu submits the price displayed at opening");
            v.Call("PurchaseMenuHandler", {1, lighting, item});
            Check(v.s.engineCommands.size() == 1, "a late lighting menu callback does not dispatch a second purchase");
        }
        else
            Check(v.s.engineCommands.empty() && v.s.shown != lighting &&
                v.s.menus.at(v.s.shown).items.front().second == "weapons", "lighting back returns to the purchase page");
    }
}
bool CompleteUtf8(std::string_view text)
{
    unsigned remaining{};
    for(unsigned char value:text)
    {
        if(remaining){if((value&0xc0)!=0x80)return false;--remaining;}
        else if(value<0x80)continue;
        else if(value>=0xc2&&value<=0xdf)remaining=1;
        else if(value>=0xe0&&value<=0xef)remaining=2;
        else if(value>=0xf0&&value<=0xf4)remaining=3;
        else return false;
    }
    return remaining==0;
}
void LayoutCases(const char* catalog)
{
    VM v;v.s.fields.clear();std::ifstream input(catalog);std::string key;
    std::size_t featureCount{};
    if (!(input >> featureCount)) throw std::runtime_error("missing feature count in JSON catalog fixture");
    int refundIndex = -1;
    std::string explanation="a";for(unsigned i=0;i<166;++i)explanation+="说";
    while(std::getline(input,key))if(!key.empty())
    {
        if (key == "damage_refund_max_per_monster") refundIndex = static_cast<int>(v.s.fields.size());
        v.s.fields.push_back({key,explanation,v.s.fields.size()<featureCount?0:2,1000000000.f,0,1000000000.f,1,1});
    }
    if (!featureCount || featureCount >= v.s.fields.size() || refundIndex < 0)
        throw std::runtime_error("incomplete JSON catalog fixture");
    const int index=v.Settings();const auto& menu=v.s.menus.at(index);
    std::vector<int> visible;
    for (int i = 0; i < static_cast<int>(v.s.fields.size()); ++i)
    {
        const auto& field = v.s.fields[i].key;
        if (field != "blind_box" && field != "blind_box_price_1" &&
            field != "blind_box_price_2" && field != "blind_box_price_3")
            visible.push_back(i);
    }
    Check(menu.perPage==5 && menu.items.size()==visible.size(), "only retired fields disappear from the five-row settings list");
    for (std::size_t i = 0; i < visible.size(); ++i)
        Check(menu.items.at(i).second == std::to_string(visible[i]), "visible setting preserves its native provider index");
    const int refundRow = static_cast<int>(std::find(visible.begin(),visible.end(),refundIndex)-visible.begin());
    Check(menu.title.size()<255&&CompleteUtf8(menu.title),"actual AMXX255-byte title remains complete UTF8");
    Check(menu.items[0].first.find("范围踢击")!=std::string::npos&&
        menu.items.at(refundRow).first.find("单怪伤害返金上限")!=std::string::npos,
        "settings reordered by JSON feature still map to short Chinese labels");
    for(const auto& entry:menu.items)
        Check(entry.first.size()<96&&CompleteUtf8(entry.first)&&entry.first.find('_')==std::string::npos&&
            entry.first.find("说")==std::string::npos,"long explanations and raw keys cannot consume menu rows");
    const auto& names=v.s.menuNames.at(index);
    Check(names.at(2)=="上一页"&&names.at(3)=="下一页"&&names.at(4)=="返回管理",
        "actual Pawn supplies complete page/back controls");
    std::size_t maximum{};
    // Match the pinned AMXX auto-color envelope. The511-byte transport
    // compatibility budget includes first/last disabled navigation and exit.
    const std::size_t pages=(menu.items.size()+4)/5;
    for(std::size_t page=0;page<pages;++page)
    {
        auto payload="\\y"+menu.title+" "+std::to_string(page+1)+"/"+std::to_string(pages)+"\n\\w\n";
        for(std::size_t i=page*5;i<std::min(menu.items.size(),(page+1)*5);++i)
            payload+="\\r"+std::to_string(i%5+1)+".\\w "+menu.items[i].first+"\n";
        payload+="\n\\d6. 上一页\n\\w\\r7. \\w下一页\n\\r0. \\w返回管理\n";
        maximum=std::max(maximum,payload.size());
        Check(payload.size()<=511&&CompleteUtf8(payload),"all menu rows and footer fit conservative native transport budget");
    }
    v.Call("CustomSettingsHandler",{1,index,refundRow});
    const auto& detail=v.s.menus.at(v.s.shown);
    Check(detail.title.size()<192&&detail.items.size()==1&&detail.title.find(explanation.substr(0,12))==std::string::npos,
        "detail menu keeps input control visible and moves full explanation out of title");
    std::string reconstructed;
    for(std::size_t i=1;i<v.s.consoleLines.size();++i)
    {
        Check(v.s.consoleLines[i].size()<=120&&CompleteUtf8(v.s.consoleLines[i]),
            "each actual console explanation chunk preserves whole UTF8 codepoints");
        reconstructed+=v.s.consoleLines[i];
    }
    Check(reconstructed==explanation,"long Chinese explanation is preserved without losing characters");
    std::cout<<"layoutPages="<<pages<<" maxMenuBytes="<<maximum<<'\n';
}
void Cases()
{
    {VM v;v.s.flags=0;Check(v.Call("CommandChooseTeam",{1})==1,"joined ordinary Scenario player gets M homepage");
        const auto& menu=v.s.menus.at(v.s.shown);Check(menu.items.size()==1&&menu.handler=="PlayerMenuHandler","ordinary homepage has player actions and no server management");
        v.Call("PlayerMenuHandler", {1, v.s.shown, 0});
        v.Call("PurchaseMenuHandler", {1, v.s.shown, 0});
        Check(v.s.edits == 0 && v.s.engineCommands.size() == 1 &&
            v.s.engineCommands.front().command == "csol_weapon_shop",
            "the ordinary purchase action opens the difficulty-gated shop");}
    for(int mode=0;mode!=3;++mode){VM v;if(mode==0)v.s.joining=1;else if(mode==1)v.s.mode=1;else v.s.connected=false;
        Check(v.Call("CommandChooseTeam",{1})==0&&v.s.shown==-1,"initial selection other mode and disconnect retain native M");}
    {VM v;v.Call("CommandChooseTeam",{1});const int menu=v.s.shown;
        Check(v.s.menus.at(menu).items.size()==2,"administrator homepage adds management branch");
        v.Call("PlayerMenuHandler",{1,menu,1});const auto& management=v.s.menus.at(v.s.shown);
        Check(management.items.size()==10&&management.items[5].first.find("立即重玩")!=std::string::npos&&management.items[7].first.find("立即发起选图投票")!=std::string::npos,
            "management preserves all eight legacy actions and adds persistent settings");}
    {VM v;const int menu=v.Management();v.Call("FinishMenuHandler",{1,menu,5});Check(v.s.replays==1,"legacy same-map replay still reaches actual plugin submission");}
    {VM v;const int menu=v.Management();v.Call("FinishMenuHandler",{1,menu,7});Check(v.s.votes==1,"legacy immediate vote still reaches actual plugin submission");}
    {
        VM v;
        for (const auto* key : {"blind_box", "blind_box_price_1", "blind_box_price_2", "blind_box_price_3"})
            v.s.fields.push_back({key,"",0,1,0,1});
        v.s.fields.push_back({"time_cycle","",0,1,0,1});
        v.s.fields.push_back({"loot_coins","",0,1,0,1});
        v.Choose(4);
        Check(v.s.edits == 1 && v.s.editIndex == 8 && v.s.menuPage == 0,
            "the first page still targets the correct field after skipping the four old controls");
        v.s.Finish(true);
        v.Poll();
        Check(v.s.menuPage == 0 && v.s.menus.at(v.s.shown).items.at(4).first.find("[关闭]") != std::string::npos,
            "a completed save preserves the visible page and updates the chosen field");
        v.Choose(5);
        Check(v.s.edits == 2 && v.s.editIndex == 9 && v.s.menuPage == 1,
            "the following item opens the second visible page");
    }
    {
        VM v;
        v.s.fields = {{"blind_box","",0,1,0,1}, {"blind_box_price_1","",1,3000,0,32000}};
        v.Settings();
        Check(v.s.menus.at(v.s.shown).destroyed && !v.s.edits && v.s.engineCommands.empty(),
            "a settings list with no visible controls never displays an empty page");
        Check(std::all_of(v.s.menus.begin(), v.s.menus.end(), [](const auto& m){ return m.second.destroyed; }),
            "an empty filtered list leaves no open handles");
    }
    for (const char* value : {"", "12.5", "99999", "301"})
    {
        VM v;
        for (const auto* key : {"blind_box", "blind_box_price_1", "blind_box_price_2", "blind_box_price_3"})
            v.s.fields.push_back({key,"",0,1,0,1});
        for (const auto* key : {"time_cycle", "loot_coins", "blood"})
            v.s.fields.push_back({key,"",0,1,0,1});
        v.s.fields.push_back({"night_flare_price","",1,300,1,32000});
        v.Choose(7);
        auto detail = v.s.shown;
        Check(v.s.menus.at(detail).items.at(0).second == "11", "a later detail carries the provider index");
        v.Call("CustomEntryHandler", {1, detail, *value ? 0 : -3});
        if (*value) v.Input(value);
        const bool valid = std::string_view(value) == "301";
        Check(v.s.edits == int(valid) && (!valid || (v.s.editIndex == 11 && v.s.editValue == 301)),
            "only valid numeric input changes the selected control");
        Check(v.s.menuPage == 1 && v.s.menus.at(v.s.shown).handler == "CustomSettingsHandler",
            "back, invalid input and save each return to the original visible settings page");
    }
    {VM v;const int menu=v.Settings();Check(v.s.menus.at(menu).items.size()==4,"settings enumerate actual native catalog");
        v.Call("CustomSettingsHandler",{1,menu,0});Check(v.s.edits==1&&v.s.busy&&v.s.fields[0].value==1&&v.s.editValue==0,
            "boolean toggle queues typed false without changing saved value prematurely");
        Check(v.s.expectedUserid==71&&v.s.expectedRevision==5&&v.NoticeContains("已排队")&&!v.NoticeContains("已永久保存"),"queued feedback carries exact identity and never claims saved");
        v.Poll();Check(!v.NoticeContains("已永久保存"),"busy poll remains queued");v.s.Finish(true);v.Poll();
        Check(v.NoticeContains("已永久保存")&&v.s.revision==6&&v.s.fields[0].value==0,"matching committed revision/value finally reports permanent saved");
        v.Choose(0);v.s.Finish(true);v.Poll();Check(v.s.fields[0].value==1&&v.s.edits==2,"boolean can be re-enabled after saved disable");}
    {
        VM v;
        v.s.fields.resize(7, v.s.fields[0]);
        v.Choose(6);
        const int queued = v.s.shown;
        Check(v.s.menuPage == 1, "a queued edit stays on the selected settings page");
        v.s.Finish(true);
        v.Poll();
        Check(v.s.shown != queued && v.s.menuPage == 1 &&
            v.s.menus.at(v.s.shown).items[6].first.find("[关闭]") != std::string::npos,
            "after saving the visible page shows the committed value on the same page");
        v.Call("CustomSettingsHandler", {1,v.s.shown,6});
        Check(v.s.edits == 2 && v.s.expectedRevision == 6 && v.s.editValue == 1,
            "the next click on the refreshed page can enable the same feature");
    }
    {
        VM v;
        v.Choose(0);
        const int management = v.Management();
        v.s.Finish(true);
        v.Poll();
        Check(v.s.shown == management, "finishing a save leaves the administrator's new menu open");
    }
    {VM v;v.Choose(0);v.s.Finish(false);v.Poll();Check(!v.NoticeContains("已永久保存")&&v.s.revision==5&&v.s.fields[0].value==1,
        "disk failure retains old state and cannot claim permanent success");}
    {VM v;v.s.immediateSaved=true;v.Choose(0);Check(!v.NoticeContains("已永久保存"),"direct saved return still waits for matching revision verification");
        v.Poll();Check(v.NoticeContains("已永久保存"),"matching direct saved result is supported without false unsubmitted feedback");}
    for(int variant=0;variant!=4;++variant){VM v;int menu=v.Settings();if(variant==0)v.s.flags=0;else if(variant==1)v.s.userid=72;else if(variant==2)v.s.mode=1;else v.s.connected=false;
        v.Call("CustomSettingsHandler",{1,menu,0});Check(v.s.edits==0,"bool selection rechecks admin userid mode and connection");}
    {VM v;int menu=v.Settings();++v.s.revision;v.Call("CustomSettingsHandler",{1,menu,0});Check(v.s.edits==0,"stale settings revision cannot mutate and refreshes");}
    {VM v;int old=v.Settings(),fresh=v.Settings();int destroyed=v.s.destroys;v.Call("CustomSettingsHandler",{1,old,0});
        Check(v.s.edits==0&&v.s.shown==fresh&&v.s.destroys==destroyed,"late old menu cannot destroy or edit current settings menu");}
    {VM v;v.Prompt(1);Check(v.s.commands==std::vector<std::string>{"messagemode csol_custom_value"},"numeric prompt executes only the fixed safe message-mode command");
        v.Input("240");Check(v.s.edits==1&&v.s.editIndex==1&&v.s.editValue==240&&v.s.expectedRevision==5,"strict integer enters typed native with captured revision");}
    {VM v;v.Prompt(2);v.Input("1.125");Check(v.s.edits==1&&v.s.editValue==1.125f,"ordinary decimal enters real-valued typed native");}
    {VM v;v.s.fields[1].maximum=1000000000;v.Prompt(1);v.Input("16777217");Check(v.s.edits==0,"integer not exactly representable by the Float native ABI is rejected without rounding");}
    for(const auto& text:{"1;quit","NaN","Infinity","1e2","1.5","-1","1 2","999999999999999999999","0","86401"})
    {VM v;v.Prompt(1);v.Input(text);Check(v.s.edits==0,"integer prompt rejects malformed fractional injection overflow and range errors");}
    for(int variant=0;variant!=5;++variant){VM v;v.Prompt(1);if(variant==0)v.s.flags=0;else if(variant==1)++v.s.userid;else if(variant==2)++v.s.revision;else if(variant==3)v.s.fields[1].key="different_identity";else v.s.busy=1;
        v.Input("240");Check(v.s.edits==0,"text submission rechecks admin connection revision key and writer busy");}
    {VM v;v.Prompt(1);v.Call("client_disconnected",{1});++v.s.userid;v.Input("240");Check(v.s.edits==0,"disconnected old prompt cannot submit into reused slot");}
    {VM v;v.Input("240");Check(v.s.edits==0,"unsolicited csol_custom_value command lacks a captured prompt");}
    {VM v;v.Choose(0);v.s.Finish(true);v.s.fields[0].value=1;v.Poll();Check(!v.NoticeContains("已永久保存"),"another value at a completed revision cannot be misreported as this save");}
    {VM v;v.Choose(0);++v.s.userid;v.s.Finish(true);v.Poll();Check(!v.NoticeContains("已永久保存"),"queued status is never delivered to a new occupant");}
}
}
int main(int argc,char** argv)
{
    try
    {
        if(argc<2||argc>4)throw std::runtime_error("provide extracted administrator .amx [root|all|layout catalog]");
        std::ifstream file(argv[1],std::ios::binary);bytecode.assign(std::istreambuf_iterator<char>(file),{});
        if(bytecode.empty())throw std::runtime_error("empty bytecode");
        if(argc==3&&std::string_view(argv[2])=="root")custom_menu_test::RootCases();
        else if(argc==4&&std::string_view(argv[2])=="layout")custom_menu_test::LayoutCases(argv[3]);
        else custom_menu_test::Cases();
    }
    catch(const std::exception& error){++failures;std::cerr<<"ERROR "<<error.what()<<'\n';}
    std::cout<<"checks="<<checks<<" failures="<<failures<<'\n';return failures?1:0;
}
