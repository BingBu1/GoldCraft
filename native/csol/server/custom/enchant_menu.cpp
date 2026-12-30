// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "interface.h"
#include "goldcraft/csol_enchant_api.hpp"
#include "../../scenario/custom/ammo_enchant.hpp"
#include "../scenario/core/game_rules_gate.h"
#include "enchant_menu.h"

namespace csol::scenario::enchant
{
static_assert(MenuLastId == Count);
namespace
{
int CurrentUser(const CSOLScenarioSdkScope& scope, CBasePlayer& player)
{
    if (!scope.Current() || !g_engfuncs.pfnGetPlayerUserId || player.has_disconnected ||
        (player.pev->flags & (FL_KILLME | FL_DORMANT | FL_FAKECLIENT))) return 0;
    const EHANDLE handle(&player);
    const int userid = GETPLAYERUSERID(player.edict());
    return scope.Current() && handle.Get<CBasePlayer>() == &player && !player.has_disconnected &&
        player.m_iJoiningState == JOINED && userid > 0 ? userid : 0;
}

CBasePlayer* Actor(const CSOLScenarioSdkScope& scope, int slot)
{
    if (!scope.Scenario() || !scope.Current() || !gpGlobals || slot < 1 || slot > 32 ||
        slot > gpGlobals->maxClients) return nullptr;
    return UTIL_PlayerByIndex(slot);
}

class EnchantMenuService final : public IEnchantMenu
{
public:
    int UserId(int slot) const override
    {
        const CSOLScenarioSdkScope scope;
        auto* player = Actor(scope, slot);
        return player ? CurrentUser(scope, *player) : 0;
    }
    bool Read(int slot, int userid, int hand, MenuState& state) override
    {
        const CSOLScenarioSdkScope scope;
        auto* player = Actor(scope, slot);
        return player && userid > 0 && (hand == 1 || hand == 2) && CurrentUser(scope, *player) == userid &&
            MenuRead(*player, hand, state) && scope.Current();
    }
    bool Submit(int slot, int userid, const MenuOrder& order) override
    {
        const CSOLScenarioSdkScope scope;
        auto* player = Actor(scope, slot);
        return player && userid > 0 && CurrentUser(scope, *player) == userid && MenuAction(*player, order);
    }
    bool Debug(int slot, int userid, int hand, int enchant, int level, int branch) override
    {
        const CSOLScenarioSdkScope scope;
        auto* player = Actor(scope, slot);
        return player && userid > 0 && CurrentUser(scope, *player) == userid &&
            MenuDebug(*player, hand, enchant, level, branch);
    }
    const char* Label(int id, int branch) const override
    {
        if (!ValidId(id) || branch < 0 || branch > 2) return nullptr;
        return branch ? Branch(id, branch) : Name(id);
    }
    void SetListener(EnchantPopupListener listener) override { listener_ = listener; }
    void Popup(CBasePlayer& player, int hand) const
    {
        if (!listener_ || (hand != 1 && hand != 2)) return;
        const CSOLScenarioSdkScope scope;
        if (!scope.Scenario() || !scope.Current()) return;
        const int slot = player.entindex();
        const int userid = CurrentUser(scope, player);
        if (userid && slot >= 1 && slot <= 32 && listener_) listener_(slot, userid, hand);
    }
private:
    EnchantPopupListener listener_{};
} menu;

EXPOSE_SINGLE_INTERFACE_GLOBALVAR(EnchantMenuService, IEnchantMenu, EnchantMenuVersion, menu);
}

void MenuPopup(CBasePlayer& player, int hand) { menu.Popup(player, hand); }
}
