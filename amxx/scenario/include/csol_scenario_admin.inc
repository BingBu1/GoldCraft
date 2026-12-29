// SPDX-License-Identifier: GPL-3.0-or-later
#if defined _csol_scenario_admin_included
    #endinput
#endif
#define _csol_scenario_admin_included

native csol_scenario_admin_api_version();
native csol_admin_weapon_api_version();
native bool:csol_admin_weapon_catalog(id, userid, &generation, &count);
native bool:csol_admin_weapon_read(id, userid, generation, index, &weapon, title[], length);
native bool:csol_admin_weapon_give(id, userid, generation, target, targetUserid, weapon);
// Reads the current player's whole coin balance as a decimal string.
native bool:csol_scenario_coin_balance(id, balance[], length);
// Modern: requested=0 means an invalid pending request. Classic: a valid
// map ID with active=requested=maximum=0, replay and map voting only.
// Unavailable returns false without changing output references.
native bool:csol_scenario_difficulty_info(&active, &requested, &maximum, &mapId);
// Trusted server plugin API. Check administrator permissions at submission.
// Updates the pending CVAR only; applies on a new map or an explicit replay.
native bool:csol_scenario_difficulty_request(mapId, difficulty);
native csol_scenario_replay_api_version();
// Queues a new challenge using pending difficulty without reloading the map.
// True means queued; duplicate requests and stale/unavailable maps are rejected.
native bool:csol_scenario_replay(mapId);
native csol_scenario_map_vote_api_version();
// GoldCraft administrator request, independent of the post-clear policy.
// Check administrator permissions before calling. True means queued for a
// safe frame, not that the vote opened or that a map change has completed.
native bool:csol_scenario_map_vote(mapId);

// Typed persistent GoldCraft settings. Reads do not grant edit authority.
enum
{
    CSOL_CUSTOM_BOOLEAN = 0,
    CSOL_CUSTOM_INTEGER,
    CSOL_CUSTOM_REAL
};
enum
{
    CSOL_CUSTOM_FAILED = -1,
    CSOL_CUSTOM_STALE = -2,
    CSOL_CUSTOM_BUSY = -3,
    CSOL_CUSTOM_UNAVAILABLE = -4,
    CSOL_CUSTOM_QUEUED = 1,
    CSOL_CUSTOM_SAVED = 2
};
native csol_custom_api_version();
native bool:csol_custom_info(&revision, &count, &busy, &result, error[], length);
native bool:csol_custom_read(index, key[], keyLength, comment[], commentLength,
    &type, &Float:value, &Float:minimum, &Float:maximum, &nextMap, &available);
// The module rechecks current ADMIN_CFG and exact userid. Queued is not saved;
// poll info and the matching revision/value before reporting durable success.
native csol_custom_edit(id, expectedUserid, revision, index, Float:value);

// One owner and one 1-based hand per quotation. ERevision is an opaque 32-bit
// snapshot returned verbatim. The server alone authorizes the payment/grant.
enum CsolEnchantState
{
    EEnabled, EGlint, EPending, EConfigured, EAwakening, ERevision,
    ETickets, EEnabledPacks, EPrice1, EPrice2, EPrice3, ERerollPrice, ERerolls,
    EOffer1, EOffer2, EOffer3, EPack, EUpgradePrice,
    EId, ELevel, EBranch, EXp, EXpNeed
};
enum
{
    ENCHANT_ROLL = 0, ENCHANT_REROLL, ENCHANT_SELECT, ENCHANT_UPGRADE,
    ENCHANT_AWAKEN, ENCHANT_ENABLE, ENCHANT_GLINT,
    // Free preview, never a grant. value = id (1..24) + 32 * mode (1 visual, 2 sound, 3 both).
    ENCHANT_PREVIEW = 7
};
native bool:csol_enchant_read(id, userid, hand, data[CsolEnchantState]);
native bool:csol_enchant_label(enchant, branch, label[], length);
native bool:csol_enchant_action(id, userid, hand, revision, action, value, price, bool:ticket = false);
// Current ADMIN_CFG actor only. All zeroes spawn a core, hand alone promotes,
// hand + enchant + level + branch sets a test enchant on the actor.
native bool:csol_enchant_debug(id, userid, hand, enchant, level, branch);
forward csol_enchant_popup(id, userid, hand);
