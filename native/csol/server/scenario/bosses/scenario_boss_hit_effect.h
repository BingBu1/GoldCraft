// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayer;
class CCSOLScenarioMessages;
namespace csol::scenario { struct ConfigError; }

// MP 113E7AE0(player), the per-hit effect of 113E6670(first argument 1) and of
// several Boss contacts (Dione 113BC80B, TeddyBear round attack).
//
// Original: SharedDataMgr (+0x1F0 of the engine block) vt30 reads +0x111, which
// the CSO lobby packet handler HW 37536270 writes (and mirrors with
// "violence_redblood 1/0"). This host has no lobby: the user decided on
// 2026-11-07 that the server cvar csol_red_blood (default 1) supplies the gate.
//
// When enabled: CSO TE115 at player origin + forward(angles)*20 + (0,0,20),
// then MPToCL {BYTE 50} to that player. CSO's TE115 (HW consumer 37853451) is
// R_BloodSprite(bloodspray.spr, blood.spr, colour 180 in CSO's sixth-argument
// palette, scale 8); the stock engine has no such palette and its own
// TE_BLOODSPRITE wire format differs. The project's established adaptation,
// shared with CTentacle and monster bullet impacts, is the bounded CsoMonFX
// Blood message (client R_BloodSprite, stock red 247, the same two sprites).
bool CSOL_BossHitEffect(const CCSOLScenarioMessages& messages, CBasePlayer& player,
    csol::scenario::ConfigError& error);

void CSOL_InitBossHitEffect(); // registers csol_red_blood
bool CSOL_BossRedBloodEnabled();  // the 113E7AF6 gate (csol_red_blood != 0)
