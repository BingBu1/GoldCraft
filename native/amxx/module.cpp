#include <Windows.h>
#include <amxxmodule.h>
#define EXT_FUNC
#include <interface.h>
#include <charconv>
#include <cstring>
#include "goldcraft/server_api.hpp"
#include "goldcraft/csol_weapon_api.hpp"
#include "goldcraft/csol_weapon_admin_api.hpp"
#include "goldcraft/csol_game_mode_api.hpp"
#include "goldcraft/csol_scenario_admin_api.hpp"
#include "goldcraft/csol_gameplay_settings_api.hpp"
#include "goldcraft/csol_enchant_api.hpp"
#include "effect_adapter.hpp"

namespace {
goldcraft::IServerControl* server=nullptr;
goldcraft::IServerGameplay* gameplay=nullptr;
csol::IWeaponService* weapons=nullptr;
csol::IWeaponAmmoService* weaponAmmo=nullptr;
csol::IWeaponAdminService* weaponAdmin=nullptr;
csol::IGameModeService* gameModes=nullptr;
csol::IScenarioAdminService* scenarioAdmin=nullptr;
csol::IScenarioCoinService* scenarioCoins=nullptr;
csol::IScenarioReplayService* scenarioReplay=nullptr;
csol::IScenarioMapVoteService* scenarioMapVote=nullptr;
csol::IGameplaySettingsService* gameplaySettings=nullptr;
bool ResolveGameplaySettings(){
    if(gameplaySettings)return true;
    auto module=GetModuleHandleA("mp.dll");
    auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
    gameplaySettings=factory?static_cast<csol::IGameplaySettingsService*>(factory(csol::GameplaySettingsServiceVersion,nullptr)):nullptr;
    return gameplaySettings!=nullptr;
}
cell AMX_NATIVE_CALL CustomVersion(AMX*,cell* p){
    return p && p[0]==0 && ResolveGameplaySettings()?1:0;
}
cell AMX_NATIVE_CALL CustomInfo(AMX* amx,cell* p){
    if(!p || p[0]!=6*sizeof(cell) || p[6]<0 || p[6]>4096 || !ResolveGameplaySettings())return 0;
    csol::GameplaySettingsStatus status;
    const bool available=gameplaySettings->Status(status);
    *MF_GetAmxAddr(amx,p[1])=static_cast<cell>(status.revision);
    *MF_GetAmxAddr(amx,p[2])=status.count;
    *MF_GetAmxAddr(amx,p[3])=status.busy;
    *MF_GetAmxAddr(amx,p[4])=static_cast<cell>(status.result);
    MF_SetAmxString(amx,p[5],status.error,p[6]);
    return available;
}
cell AMX_NATIVE_CALL CustomRead(AMX* amx,cell* p){
    if(!p || p[0]!=11*sizeof(cell) || p[3]<0 || p[3]>4096 || p[5]<0 || p[5]>4096 ||
        !ResolveGameplaySettings())return 0;
    csol::GameplaySetting entry;
    if(!gameplaySettings->Read(p[1],entry))return 0;
    MF_SetAmxString(amx,p[2],entry.key,p[3]);
    MF_SetAmxString(amx,p[4],entry.comment,p[5]);
    *MF_GetAmxAddr(amx,p[6])=static_cast<cell>(entry.type);
    *MF_GetAmxAddr(amx,p[7])=amx_ftoc(static_cast<float>(entry.value));
    *MF_GetAmxAddr(amx,p[8])=amx_ftoc(static_cast<float>(entry.minimum));
    *MF_GetAmxAddr(amx,p[9])=amx_ftoc(static_cast<float>(entry.maximum));
    *MF_GetAmxAddr(amx,p[10])=entry.nextMap;
    *MF_GetAmxAddr(amx,p[11])=entry.available;
    return 1;
}
cell AMX_NATIVE_CALL CustomEdit(AMX*,cell* p){
    // ADMIN_CFG is flag h (1<<7) in the pinned amxconst.inc. The actor must
    // remain live and privileged after the engine userid query as well.
    constexpr int AdminCfg=1<<7;
    if(!p || p[0]!=5*sizeof(cell) || p[1]<1 || p[1]>32 || p[2]<=0 ||
        !MF_IsPlayerIngame(p[1]) || !(MF_GetPlayerFlags(p[1])&AdminCfg) ||
        !ResolveGameplaySettings() || gameplaySettings->UserId(p[1])!=p[2] ||
        !MF_IsPlayerIngame(p[1]) || !(MF_GetPlayerFlags(p[1])&AdminCfg))return -1;
    return static_cast<cell>(gameplaySettings->Edit(p[1],p[2],static_cast<std::uint32_t>(p[3]),p[4],amx_ctof(p[5])));
}
bool ResolveScenarioMapVote(){
    if(scenarioMapVote)return true;
    auto module=GetModuleHandleA("mp.dll");
    auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
    scenarioMapVote=factory?static_cast<csol::IScenarioMapVoteService*>(factory(csol::ScenarioMapVoteServiceVersion,nullptr)):nullptr;
    return scenarioMapVote!=nullptr;
}
cell AMX_NATIVE_CALL ScenarioMapVoteVersion(AMX*,cell* p){
    return p && p[0]==0 && ResolveScenarioMapVote()?1:0;
}
cell AMX_NATIVE_CALL ScenarioMapVoteRequest(AMX*,cell* p){
    return p && p[0]==sizeof(cell) && ResolveScenarioMapVote() && scenarioMapVote->RequestMapVote(p[1]);
}
bool ResolveScenarioReplay(){
    if(scenarioReplay)return true;
    auto module=GetModuleHandleA("mp.dll");
    auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
    scenarioReplay=factory?static_cast<csol::IScenarioReplayService*>(factory(csol::ScenarioReplayServiceVersion,nullptr)):nullptr;
    return scenarioReplay!=nullptr;
}
cell AMX_NATIVE_CALL ScenarioReplayVersion(AMX*,cell* p){
    return p && p[0]==0 && ResolveScenarioReplay()?1:0;
}
cell AMX_NATIVE_CALL ScenarioReplayRequest(AMX*,cell* p){
    return p && p[0]==sizeof(cell) && ResolveScenarioReplay() && scenarioReplay->RequestReplay(p[1]);
}
bool ResolveScenarioAdmin(){
    if(scenarioAdmin)return true;
    auto module=GetModuleHandleA("mp.dll");
    auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
    scenarioAdmin=factory?static_cast<csol::IScenarioAdminService*>(factory(csol::ScenarioAdminServiceVersion,nullptr)):nullptr;
    return scenarioAdmin!=nullptr;
}
cell AMX_NATIVE_CALL ScenarioAdminVersion(AMX*,cell* p){
    return p && p[0]==0 && ResolveScenarioAdmin()?1:0;
}
cell AMX_NATIVE_CALL ScenarioCoinBalance(AMX* amx, cell* params)
{
    if (!params || params[0] != 3 * sizeof(cell) || params[3] < 1 || params[3] > 32)
        return 0;
    if (!scenarioCoins)
    {
        const auto module = GetModuleHandleA("mp.dll");
        const auto factory = module ? reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module, "CreateInterface")) : nullptr;
        if (factory)
            scenarioCoins = static_cast<csol::IScenarioCoinService*>(factory(csol::ScenarioCoinServiceVersion, nullptr));
    }
    std::int64_t amount{};
    if (!scenarioCoins || !scenarioCoins->Balance(params[1], amount)) return 0;
    char text[32]{};
    const auto result = std::to_chars(text, text + sizeof(text) - 1, amount);
    if (result.ec != std::errc{} || result.ptr - text > params[3]) return 0;
    MF_SetAmxString(amx, params[2], text, params[3]);
    return 1;
}
bool ResolveWeaponAdmin()
{
    if (weaponAdmin) return true;
    const auto module = GetModuleHandleA("mp.dll");
    const auto factory = module ? reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module, "CreateInterface")) : nullptr;
    weaponAdmin = factory ? static_cast<csol::IWeaponAdminService*>(factory(csol::WeaponAdminServiceVersion, nullptr)) : nullptr;
    return weaponAdmin != nullptr;
}
bool WeaponAdministrator(int slot, int userid)
{
    constexpr int adminCfg = 1 << 7;
    return slot >= 1 && slot <= 32 && userid > 0 && MF_IsPlayerIngame(slot) &&
        (MF_GetPlayerFlags(slot) & adminCfg) && ResolveWeaponAdmin() && weaponAdmin->UserId(slot) == userid &&
        MF_IsPlayerIngame(slot) && (MF_GetPlayerFlags(slot) & adminCfg);
}
cell AMX_NATIVE_CALL WeaponAdminVersion(AMX*, cell* p)
{ return p && p[0] == 0 && ResolveWeaponAdmin(); }
cell AMX_NATIVE_CALL WeaponAdminCatalog(AMX* amx, cell* p)
{
    if (!p || p[0] != 4 * sizeof(cell) || !WeaponAdministrator(p[1], p[2])) return 0;
    std::uint32_t generation{};
    int count{};
    if (!weaponAdmin->Catalog(generation, count)) return 0;
    *MF_GetAmxAddr(amx, p[3]) = static_cast<cell>(generation);
    *MF_GetAmxAddr(amx, p[4]) = count;
    return 1;
}
cell AMX_NATIVE_CALL WeaponAdminRead(AMX* amx, cell* p)
{
    if (!p || p[0] != 7 * sizeof(cell) || p[7] < 1 || p[7] > 127 ||
        !WeaponAdministrator(p[1], p[2])) return 0;
    csol::AdminWeaponInfo info;
    if (!weaponAdmin->Read(static_cast<std::uint32_t>(p[3]), p[4], info)) return 0;
    *MF_GetAmxAddr(amx, p[5]) = info.id;
    MF_SetAmxString(amx, p[6], info.title, p[7]);
    return 1;
}
cell AMX_NATIVE_CALL WeaponAdminGive(AMX*, cell* p)
{
    if (!p || p[0] != 6 * sizeof(cell) || p[4] < 1 || p[4] > 32 || p[5] <= 0 ||
        !WeaponAdministrator(p[1], p[2]) || !MF_IsPlayerIngame(p[4])) return 0;
    return weaponAdmin->Give(static_cast<std::uint32_t>(p[3]), p[4], p[5], p[6]);
}
csol::IEnchantMenu* enchantMenu{};
int enchantForward = -1;

bool ResolveEnchantMenu()
{
    if (enchantMenu) return true;
    const auto module = GetModuleHandleA("mp.dll");
    const auto factory = module ? reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module, "CreateInterface")) : nullptr;
    enchantMenu = factory ? static_cast<csol::IEnchantMenu*>(factory(csol::EnchantMenuVersion, nullptr)) : nullptr;
    return enchantMenu != nullptr;
}

bool EnchantActor(int slot, int userid, bool admin)
{
    constexpr int adminCfg = 1 << 7;
    const auto authorized = [=] {
        return MF_IsPlayerIngame(slot) && (!admin || (MF_GetPlayerFlags(slot) & adminCfg));
    };
    return slot >= 1 && slot <= 32 && userid > 0 && authorized() && ResolveEnchantMenu() &&
        enchantMenu->UserId(slot) == userid && authorized();
}

cell AMX_NATIVE_CALL EnchantRead(AMX* amx, cell* p)
{
    if (!p || p[0] != 4 * sizeof(cell) || (p[3] != 1 && p[3] != 2) || !EnchantActor(p[1], p[2], false)) return 0;
    csol::scenario::enchant::MenuState state;
    if (!enchantMenu->Read(p[1], p[2], p[3], state)) return 0;
    const cell snapshot[]{
        state.enabled, state.glint, state.pending, state.configured, state.awakening, static_cast<cell>(state.revision),
        state.tickets, state.enabledPacks, state.price[0], state.price[1], state.price[2], state.rerollPrice,
        state.rerollCount, state.offered[0], state.offered[1], state.offered[2], state.pack, state.upgradePrice,
        state.id, state.level, state.branch, state.xp, state.xpNeed
    };
    static_assert(sizeof(snapshot) == 23 * sizeof(cell)); // CsolEnchantState
    auto* out = MF_GetAmxAddr(amx, p[4]);
    if (!out) return 0;
    for (const auto value : snapshot) *out++ = value;
    return 1;
}

cell AMX_NATIVE_CALL EnchantLabel(AMX* amx, cell* p)
{
    if (!p || p[0] != 4 * sizeof(cell) || p[1] < 1 || p[1] > csol::scenario::enchant::MenuLastId || p[2] < 0 || p[2] > 2 ||
        p[4] < 1 || p[4] > 127 || !ResolveEnchantMenu()) return 0;
    const auto* label = enchantMenu->Label(p[1], p[2]);
    if (!label || !*label || std::strlen(label) > static_cast<std::size_t>(p[4])) return 0;
    MF_SetAmxString(amx, p[3], label, p[4]);
    return 1;
}

cell AMX_NATIVE_CALL EnchantAction(AMX*, cell* p)
{
    using Order = csol::scenario::enchant::MenuOrder;
    using Action = Order::Action;
    if (!p || p[0] != 8 * sizeof(cell) || (p[3] != 1 && p[3] != 2) || p[7] < 0 ||
        (p[8] != 0 && p[8] != 1) || (p[8] && p[7])) return 0;
    const Order order{static_cast<std::uint32_t>(p[4]), p[3], static_cast<Action>(p[5]), p[6], p[7], p[8] != 0};
    bool admin{};
    switch (order.action)
    {
    case Action::Enable:
    case Action::Glint:
        if (order.price || order.ticket || (order.value != 0 && order.value != 1)) return 0;
        admin = true;
        break;
    case Action::Roll:
        if (order.value < 1 || order.value > 3) return 0;
        break;
    case Action::Reroll:
        if (order.value || order.ticket) return 0;
        break;
    case Action::Preview:
        if (!order.ValidPreview()) return 0;
        break;
    case Action::Select:
        if (order.value < 1 || order.value > csol::scenario::enchant::MenuLastId || order.ticket || order.price) return 0;
        break;
    case Action::Upgrade:
        if (order.value) return 0;
        break;
    case Action::Awaken:
        if (order.value != 1 && order.value != 2) return 0;
        break;
    default: return 0;
    }
    return EnchantActor(p[1], p[2], admin) && enchantMenu->Submit(p[1], p[2], order);
}

cell AMX_NATIVE_CALL EnchantDebug(AMX*, cell* p)
{
    if (!p || p[0] != 6 * sizeof(cell) || p[3] < 0 || p[3] > 2 || p[4] < 0 || p[4] > csol::scenario::enchant::MenuLastId) return 0;
    if (!p[4])
    {
        if (p[5] || p[6]) return 0;
    }
    else if (!p[3] || p[5] < 1 || p[5] > 4 || (p[5] == 4 ? p[6] != 1 && p[6] != 2 : p[6] != 0)) return 0;
    return EnchantActor(p[1], p[2], true) && enchantMenu->Debug(p[1], p[2], p[3], p[4], p[5], p[6]);
}

void EnchantPopup(int slot, int userid, int hand)
{
    if (enchantForward >= 0 && slot >= 1 && slot <= 32 && userid > 0 && (hand == 1 || hand == 2) &&
        MF_IsPlayerIngame(slot))
        MF_ExecuteForward(enchantForward, slot, userid, hand);
}

cell AMX_NATIVE_CALL ScenarioDifficultyInfo(AMX* amx,cell* p){
    if(!p || p[0]!=4*sizeof(cell) || !ResolveScenarioAdmin())return 0;
    csol::ScenarioDifficultyInfo info;
    if(!scenarioAdmin->DifficultyInfo(info))return 0;
    *MF_GetAmxAddr(amx,p[1])=info.active;
    *MF_GetAmxAddr(amx,p[2])=info.requested;
    *MF_GetAmxAddr(amx,p[3])=info.maximum;
    *MF_GetAmxAddr(amx,p[4])=info.mapId;
    return 1;
}
cell AMX_NATIVE_CALL ScenarioDifficultyRequest(AMX*,cell* p){
    return p && p[0]==2*sizeof(cell) && ResolveScenarioAdmin() && scenarioAdmin->RequestDifficulty(p[1],p[2]);
}
bool ResolveGameModes(){
    if(gameModes)return true;
    auto module=GetModuleHandleA("mp.dll");
    auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
    gameModes=factory?static_cast<csol::IGameModeService*>(factory(csol::GameModeServiceVersion,nullptr)):nullptr;
    return gameModes!=nullptr;
}
cell AMX_NATIVE_CALL GameModeVersion(AMX*,cell*){return ResolveGameModes()?1:0;}
cell AMX_NATIVE_CALL GameModeCurrent(AMX*,cell*){return ResolveGameModes()?gameModes->LockedMode():-1;}
cell AMX_NATIVE_CALL GameModeConfirm(AMX*,cell* p){
    return p[0]==sizeof(cell)&&ResolveGameModes()&&gameModes->ConfirmPluginIsolation(p[1]);
}
bool ResolveWeapons(){
    if(weapons)return true;
    auto module=GetModuleHandleA("mp.dll");
    auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
    weapons=factory?static_cast<csol::IWeaponService*>(factory(csol::WeaponServiceVersion,nullptr)):nullptr;
    return weapons!=nullptr;
}
cell AMX_NATIVE_CALL WeaponVersion(AMX*,cell*){return ResolveWeapons()?1:0;}
cell AMX_NATIVE_CALL WeaponCanBuy(AMX*,cell* p){return ResolveWeapons()?weapons->CanBuy(p[1],p[2]):0;}
cell AMX_NATIVE_CALL WeaponBuy(AMX*,cell* p){return ResolveWeapons()?weapons->Buy(p[1],p[2]):0;}
cell AMX_NATIVE_CALL WeaponZombieMode(AMX*,cell* p){if(!ResolveWeapons())return 0;weapons->SetZombieMode(p[1]!=0);return 1;}
cell AMX_NATIVE_CALL WeaponPlayerRole(AMX*,cell* p){if(!ResolveWeapons())return 0;weapons->SetPlayerRole(p[1],p[2]);return 1;}
cell AMX_NATIVE_CALL WeaponRefill(AMX*,cell* p){
    if(!weaponAmmo){
        auto module=GetModuleHandleA("mp.dll");
        auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
        weaponAmmo=factory?static_cast<csol::IWeaponAmmoService*>(factory(csol::WeaponAmmoServiceVersion,nullptr)):nullptr;
    }
    return weaponAmmo?weaponAmmo->Refill(p[1]):0;
}
int changed_forward=-1;
int guard_forward=-1,attack_forward=-1;
bool Resolve(){
    if(server)return true;
    auto module=GetModuleHandleA("mp.dll");
    auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):nullptr;
    server=factory?static_cast<goldcraft::IServerControl*>(factory(goldcraft::server_control_api_version,nullptr)):nullptr;
    gameplay=factory?static_cast<goldcraft::IServerGameplay*>(factory(goldcraft::server_gameplay_api_version,nullptr)):nullptr;
    return server!=nullptr;
}
cell AMX_NATIVE_CALL ApiVersion(AMX*,cell*){return Resolve()?1:0;}
cell AMX_NATIVE_CALL GetForm(AMX*,cell* params){return Resolve()?server->GetForm(params[1]):-1;}
cell AMX_NATIVE_CALL IsPaired(AMX*,cell* params){return Resolve()?server->IsPaired(params[1]):0;}
cell AMX_NATIVE_CALL SetForm(AMX*,cell* params){return Resolve()?server->SetForm(params[1],params[2]):-3;}
cell AMX_NATIVE_CALL GameplayVersion(AMX*,cell*){Resolve();return gameplay?1:0;}
cell AMX_NATIVE_CALL PlayerFlags(AMX*,cell* p){Resolve();return gameplay?gameplay->GetPlayerFlags(p[1]):-2;}
cell AMX_NATIVE_CALL PlayerAttack(AMX*,cell* p){Resolve();return gameplay?gameplay->GetPlayerAttack(p[1],p[2]):0;}
int FormAllowed(int player,int requested){
    return guard_forward>=0&&MF_ExecuteForward(guard_forward,player,requested)>=1; // Pawn PLUGIN_HANDLED
}
void PlayerAttackApplied(int victim,int attacker,int kind,float health,float armor){
    if(attack_forward>=0)MF_ExecuteForward(attack_forward,victim,attacker,kind,health,armor);
}
void FormChanged(int player,int previous,int current){
    if(changed_forward>=0)MF_ExecuteForward(changed_forward,player,previous,current);
}
const AMX_NATIVE_INFO natives[]={
    {"csol_admin_weapon_api_version", WeaponAdminVersion},
    {"csol_admin_weapon_catalog", WeaponAdminCatalog},
    {"csol_admin_weapon_read", WeaponAdminRead},
    {"csol_admin_weapon_give", WeaponAdminGive},
    {"csol_enchant_read", EnchantRead},
    {"csol_enchant_label", EnchantLabel},
    {"csol_enchant_action", EnchantAction},
    {"csol_enchant_debug", EnchantDebug},
    {"csol_custom_api_version",CustomVersion},
    {"csol_custom_info",CustomInfo},
    {"csol_custom_read",CustomRead},
    {"csol_custom_edit",CustomEdit},
    {"csol_scenario_admin_api_version",ScenarioAdminVersion},
    {"csol_scenario_coin_balance", ScenarioCoinBalance},
    {"csol_scenario_difficulty_info",ScenarioDifficultyInfo},
    {"csol_scenario_difficulty_request",ScenarioDifficultyRequest},
    {"csol_scenario_replay_api_version",ScenarioReplayVersion},
    {"csol_scenario_replay",ScenarioReplayRequest},
    {"csol_scenario_map_vote_api_version",ScenarioMapVoteVersion},
    {"csol_scenario_map_vote",ScenarioMapVoteRequest},
    {"csol_game_mode_api_version",GameModeVersion},{"csol_game_mode_current",GameModeCurrent},
    {"csol_game_mode_confirm",GameModeConfirm},
    {"csol_weapon_api_version",WeaponVersion},{"csol_weapon_can_buy",WeaponCanBuy},{"csol_weapon_buy",WeaponBuy},
    {"csol_weapon_zombie_mode",WeaponZombieMode},{"csol_weapon_player_role",WeaponPlayerRole},
    {"csol_weapon_refill_ammo",WeaponRefill},
    {"gc_api_version",ApiVersion},{"gc_get_form",GetForm},{"gc_is_paired",IsPaired},{"gc_set_form",SetForm},
    {"gc_gameplay_api_version",GameplayVersion},{"gc_player_flags",PlayerFlags},{"gc_player_attack",PlayerAttack},{nullptr,nullptr}
};
}
void OnAmxxAttach(){MF_AddNatives(natives);goldcraft::amxx_effects::OnAttach();}
void OnPluginsLoaded(){
    if(ResolveGameModes())gameModes->BeginMap();
    goldcraft::amxx_effects::OnPluginsLoaded();
    if (ResolveEnchantMenu())
    {
        enchantForward = MF_RegisterForward("csol_enchant_popup", ET_IGNORE, FP_CELL, FP_CELL, FP_CELL, FP_DONE);
        if (enchantForward >= 0) enchantMenu->SetListener(EnchantPopup);
    }
    if(!Resolve()){MF_Log("GoldCraft ReGameDLL server API unavailable");return;}
    changed_forward=MF_RegisterForward("goldcraft_form_changed",ET_IGNORE,FP_CELL,FP_CELL,FP_CELL,FP_DONE);
    server->SetFormListener(FormChanged);
    if(gameplay){
        guard_forward=MF_RegisterForward("goldcraft_form_request",ET_CONTINUE,FP_CELL,FP_CELL,FP_DONE);
        attack_forward=MF_RegisterForward("goldcraft_player_attack_post",ET_IGNORE,FP_CELL,FP_CELL,FP_CELL,FP_FLOAT,FP_FLOAT,FP_DONE);
        gameplay->SetFormGuard(FormAllowed);gameplay->SetPlayerAttackListener(PlayerAttackApplied);
    }
}
void OnPluginsUnloading(){
    enchantForward = -1;
    if (enchantMenu) enchantMenu->SetListener(nullptr);
    enchantMenu = nullptr;
    if(weapons)weapons->SetZombieMode(false);
    goldcraft::amxx_effects::OnPluginsUnloading();if(server)server->SetFormListener(nullptr);
    if(gameplay){gameplay->SetFormGuard(nullptr);gameplay->SetPlayerAttackListener(nullptr);}
    changed_forward=guard_forward=attack_forward=-1;
    if(gameModes)gameModes->EndMap();
}
void OnAmxxDetach(){OnPluginsUnloading();server=nullptr;gameplay=nullptr;weapons=nullptr;weaponAmmo=nullptr;weaponAdmin=nullptr;gameModes=nullptr;scenarioAdmin=nullptr;scenarioCoins=nullptr;scenarioReplay=nullptr;scenarioMapVote=nullptr;gameplaySettings=nullptr;}
