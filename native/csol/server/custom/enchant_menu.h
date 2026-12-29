// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../include/goldcraft/csol_enchant_state.hpp"

class CBasePlayer;

namespace csol::scenario::enchant
{
bool MenuRead(CBasePlayer&, int hand, MenuState&);
bool MenuAction(CBasePlayer&, const MenuOrder&);
// hand=0 for a test core. id=0 and hand=1/2 to promote an equipped slot.
bool MenuDebug(CBasePlayer&, int hand, int id, int level, int branch);

// Push the updated hand after a core pickup or an asynchronous purchase.
// The AMXX listener rechecks the current userid before opening the page.
void MenuPopup(CBasePlayer&, int hand);
}
