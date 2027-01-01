// SPDX-License-Identifier: GPL-3.0-or-later
#include <amxmodx>
#include <amxmisc>
#include <reapi>
#include <csol_game_mode>
#include <csol_scenario_admin>
#include <csol_difficulty_ballot>

#define PLUGIN_NAME "GoldCraft 大灾变管理"

new g_FinishAction;
new g_NextMap;
new g_LootCoinsEnabled;
new g_AmmoRefillEnabled, g_AmmoRefillPrice;
new g_NightEquipmentEnabled, g_NightEquipmentPrices[2];
new const g_NightEquipmentAliases[][] = { "cof_lantern", "cof_flare" };
new const g_NightEquipmentNames[][] = { "提灯", "照明弹" };
new const g_NightEquipmentPriceCvars[][] = {
    "csol_custom_night_lantern_price", "csol_custom_night_flare_price"
};
const CustomItemsPerPage = 5;
new g_Menu[33];
new bool:g_ShowingSettings[33];
new g_MenuMap[33];
new g_MenuUserid[33];
new g_MenuRevision[33];
new g_GiveTarget[33], g_GiveUserid[33], g_GiveGeneration[33];
new g_InputUserid[33], g_InputRevision[33], g_InputSetting[33], g_InputType[33];
new g_InputKey[33][64];
new g_PendingUserid[33], g_PendingRevision[33], g_PendingSetting[33], g_PendingPolls[33];
new Float:g_PendingValue[33];
const TASK_CUSTOM_SAVE = 27400;
new const g_CustomKeys[][] = {
    "kick",
    "time_cycle",
    "blind_box",
    "mastery",
    "cof_sprint",
    "blood",
    "dusk_buff",
    "night_buff",
    "zombie_population",
    "random_horde",
    "damage_refund_cap",
    "night_player_lights",
    "zombie_gibs",
    "weapon_cleaning",
    "weapon_permit",
    "cof_start",
    "zombie_speed_cap",
    "zombie_kill_money_cap",
    "loot_coins",
    "night_equipment",
    "ammo_refill",
    "special_infected",
    "special_boost",
    "raid_devices",
    "midday_seconds",
    "dusk_seconds",
    "blind_box_price_1",
    "blind_box_price_2",
    "blind_box_price_3",
    "mastery_threshold_1",
    "mastery_threshold_2",
    "mastery_threshold_3",
    "mastery_reload_1",
    "mastery_reload_2",
    "mastery_damage_2",
    "mastery_damage_3",
    "mastery_fire_rate_3",
    "sprint_maximum",
    "sprint_drain_per_second",
    "sprint_recovery_per_second",
    "sprint_speed",
    "walk_speed",
    "jump_cost",
    "kick_cost",
    "dusk_maximum_multiplier",
    "dusk_recovery_multiplier",
    "dusk_speed_multiplier",
    "dusk_regen_per_second",
    "night_damage_multiplier",
    "night_speed_multiplier",
    "night_regen_per_second",
    "midday_zombie_base",
    "dusk_zombie_base",
    "night_zombie_base",
    "zombies_per_player",
    "horde_interval_seconds",
    "horde_probability",
    "horde_duration_seconds",
    "damage_refund_max_per_monster",
    "dusk_light_level",
    "night_light_level",
    "light_step_seconds",
    "night_fog_density",
    "night_fog_color",
    "night_fog_start",
    "night_fog_end",
    "night_fog_skybox",
    "sprint_cost_per_unit",
    "night_player_light_radius",
    "night_player_light_brightness",
    "night_player_light_color",
    "horde_extra_zombies",
    "blood_splash_radius",
    "zombie_gib_chance",
    "zombie_gib_melee_head_chance",
    "weapon_cleaning_price",
    "weapon_permit_price",
    "cof_start_reserve_min",
    "cof_start_reserve_max",
    "zombie_speed_limit",
    "night_zombie_speed_limit",
    "zombie_kill_money_limit",
    "loot_coins_min_1",
    "loot_coins_max_1",
    "loot_coins_min_2",
    "loot_coins_max_2",
    "loot_coins_min_3",
    "loot_coins_max_3",
    "loot_coins_min_4",
    "loot_coins_max_4",
    "loot_coins_min_5",
    "loot_coins_max_5",
    "loot_coins_min_6",
    "loot_coins_max_6",
    "loot_coins_min_7",
    "loot_coins_max_7",
    "night_lantern_price",
    "night_flare_price",
    "ammo_refill_price",
    "walk_speed_multiplier"
};
new const g_CustomNames[][] = {
    "范围踢击",
    "时间系统",
    "武器补给",
    "武器熟练度",
    "体力与奔跑",
    "模型血迹",
    "黄昏强化",
    "夜晚强化",
    "僵尸数量",
    "随机尸潮",
    "伤害返金限制",
    "夜晚随身照明",
    "僵尸爆尸",
    "血迹清洗",
    "一次武器选购",
    "随机开局装备",
    "僵尸移速限制",
    "普通僵尸击杀奖励限制",
    "战利品金币",
    "夜晚照明装备",
    "补满弹药",
    "特别感染者自动刷出",
    "特感强化",
    "地图装置",
    "正午时长",
    "黄昏时长",
    "CoF补给价格",
    "CS补给价格",
    "CSOL补给价格",
    "熟练度一档击杀",
    "熟练度二档击杀",
    "熟练度三档击杀",
    "一档换弹倍率",
    "二档换弹倍率",
    "二档伤害倍率",
    "三档伤害倍率",
    "三档射速倍率",
    "体力上限",
    "奔跑体力消耗",
    "体力恢复速度",
    "奔跑速度",
    "普通行走速度",
    "跳跃体力消耗",
    "踢击体力消耗",
    "黄昏体力倍率",
    "黄昏恢复倍率",
    "黄昏移速倍率",
    "黄昏每秒回血",
    "夜晚伤害倍率",
    "夜晚移速倍率",
    "夜晚每秒回血",
    "正午基础怪量",
    "黄昏基础怪量",
    "夜晚基础怪量",
    "每人增加怪量",
    "尸潮抽样间隔",
    "尸潮触发概率",
    "尸潮持续时长",
    "单怪伤害返金上限",
    "黄昏光照档位",
    "夜晚光照档位",
    "变暗步进间隔",
    "夜晚雾密度",
    "夜晚雾颜色",
    "夜晚雾起始距离",
    "夜晚雾结束距离",
    "夜晚天空盒雾",
    "奔跑每单位耗体力",
    "随身光半径",
    "随身光亮度",
    "随身光颜色",
    "尸潮增加怪量",
    "血迹溅射距离",
    "普通击杀爆尸概率",
    "武器爆头爆尸概率",
    "清洗费用",
    "一次武器选购费用",
    "开局备弹下限",
    "开局备弹上限",
    "基础僵尸移速上限",
    "夜晚僵尸移速上限",
    "入门难度普通僵尸击杀金钱上限",
    "入门金币下限",
    "入门金币上限",
    "普通金币下限",
    "普通金币上限",
    "困难金币下限",
    "困难金币上限",
    "噩梦金币下限",
    "噩梦金币上限",
    "地狱金币下限",
    "地狱金币上限",
    "炼狱金币下限",
    "炼狱金币上限",
    "炼狱Ⅰ金币下限",
    "炼狱Ⅰ金币上限",
    "提灯价格",
    "照明弹价格",
    "补满弹药价格",
    "黄昏和夜晚步行倍率"
};

new g_BallotState = -1;

// Display only. The game DLL owns XP, coins, tickets and every pending choice.
enum
{
    EnchantNone, EnchantEntry, EnchantHome, EnchantPacks, EnchantOffers,
    EnchantUpgrade, EnchantBranches, EnchantDetails, EnchantAdmin, EnchantGive,
    EnchantGallery, EnchantPreview
};
// A preview cursor refers to the displayed hand snapshot, never to a new roll.
new g_PreviewFrom[33], g_PreviewIndex[33], g_PreviewMode[33];
new const g_PreviewModes[][] = { "", "特效", "音效", "合播" };
const GALLERY_ROWS = 6;
// Keep the operating slot when browsing details or testing the other hand.
new g_EnchantSelected[33], g_EnchantHand[33], g_EnchantPage[33];
new g_EnchantData[33][CsolEnchantState];
// A hand can have both an unpaid core choice and a paid set of offers.
new g_EnchantChoice[33][2];
new bool:g_EnchantTicket[33];
new g_EnchantPopupUserid[33], g_EnchantPopupHand[33];
const TASK_ENCHANT_SAVE = 27500;
enum _:EnchantWatch { WatchUserid, WatchMenu, WatchHand };
new g_EnchantDisabled = -1;
new const g_EnchantHands[][] = { "", "主武器槽", "副武器槽" };
new const g_EnchantPacks[][] = { "", "元素控场包", "军火改造包", "黑市禁忌包" };
new const g_EnchantLevels[][] = { "", "Lv.1", "Lv.2", "Lv.3", "Lv.MAX" };
// Short mechanics, without hardcoding server-adjustable prices or proc numbers.
new const g_EnchantEffects[][] = {
    "",
    "向附近敌人弹射连锁闪电",
    "叠加寒霜，冻住普通僵尸",
    "每发叠加持续伤害，满层引爆并扩散腐蚀",
    "小范围爆炸，对红墙增伤",
    "生成黑洞，聚拢普通僵尸",
    "爆头击杀直接补充弹匣",
    "命中回体，击杀回血回甲",
    "消耗生命换取高伤和补弹",
    "点燃敌人，持续造成灼伤",
    "击杀留下减速伤敌的毒池",
    "白金闪爆，定住普通僵尸",
    "击杀可获得更多局内现金",
    "命中队友时为其恢复生命",
    "标记强敌，提高全队伤害",
    "强力击退普通僵尸",
    "命中敌人或墙壁后弹向敌人",
    "贯穿敌人，越穿伤害越高",
    "向目标身后散射破片",
    "直接处决残血普通僵尸",
    "弹匣余量低时伤害提高",
    "连续命中同一目标加速增伤",
    "停火充能，蓄满发射贯穿光束",
    "附魔伤害随机浮动，偶发核爆",
    "给敌人装上定时炸弹",
    "每枪一道贯穿激光，升级加宽增伤",
    "持键不断束，霰弹逐粒贯穿，升级加宽增伤"
};
new const g_EnchantA[][] = {
    "",
    "爆头触发电弧时追加落雷",
    "冻结时再冻住一名附近敌人",
    "腐蚀穿甲，满层后再按生命比例持续掉血",
    "爆炸后再引爆两枚破片",
    "坍缩时处决圈内残血普通怪",
    "爆头击杀后下一发穿透暴击",
    "击杀缩短踢击冷却，强化近战",
    "抵御致命伤并狂暴，吞食除外",
    "燃烧的敌人死亡时留下火域",
    "相邻毒池扩散，伤害更高",
    "照亮特感和首领，追加光伤",
    "局内现金越多，附魔伤害越高",
    "连续治疗同一队友后释放治疗雾",
    "击杀标记目标为附近队友补弹回体",
    "换弹完成后用气浪击退前方敌人",
    "每次跳弹都提高下一击伤害",
    "弹道残留热束，灼伤经过的敌人",
    "破片修正弹道，瞄准后排要害",
    "处决后补充弹匣，加快换弹",
    "最后一发引发范围震爆",
    "叠满后有机会不消耗子弹",
    "光束沿途留下灼烧区域",
    "附魔伤害保底提高至一倍",
    "炸弹可传给附近幸存的普通怪",
    "首个敌人处向左右分出两道细激光",
    "命中首敌后向六个方向贯穿"
};
new const g_EnchantB[][] = {
    "",
    "使强敌感电易伤，可打断警笛头",
    "对受寒目标提高暴击和爆头伤害",
    "引爆扩散更多层，目标死亡也传递部分层数",
    "爆炸对障碍物、特感和首领增伤",
    "按吸入数量为附近队友回体补弹",
    "高专注有机会免耗弹，爆头补雷",
    "将溢出的治疗转为临时护甲",
    "自损生命时向近处敌人发射血刺",
    "爆头引爆目标剩余的灼烧伤害",
    "池内死亡引发毒爆，持续伤敌",
    "为队友清除减速与耳鸣并回体",
    "累计击杀后掉落全队可领的赏金袋",
    "将溢出的治疗转为队友临时护甲",
    "目标死亡后自动标记附近强敌",
    "轰飞的僵尸撞飞沿途其他僵尸",
    "跳弹命中时按爆头结算",
    "贯穿特感和首领时无视护甲减伤",
    "破片令敌人持续流血",
    "处决使周围普通僵尸减速",
    "打空弹匣后大幅加快换弹",
    "叠满后附加穿甲和灼烧伤害",
    "连杀或命中特感返还部分充能",
    "核爆附加范围冲击波",
    "爆炸对特感和首领造成双倍伤害",
    "连续命中同一目标升温，满热追加灼烧",
    "命中首敌引发微型绿色爆炸"
};


public plugin_init()
{
    for (new id; id < sizeof g_Menu; id++) g_Menu[id] = -1;
    register_plugin(PLUGIN_NAME, "0.8.0", "GoldCraft contributors");
    register_clcmd("chooseteam", "CommandChooseTeam", -1, "", 0);
    register_concmd("amx_scenario_menu", "CommandMenu", ADMIN_CFG, "打开大灾变管理", 0);
    register_concmd("amx_scenario_difficulty", "CommandDifficulty", ADMIN_CFG, "[1..7] 设置下次重玩难度", 0);
    register_concmd("amx_scenario_replay", "CommandReplay", ADMIN_CFG, "按待用难度重玩当前地图，无需重新载图", 0);
    register_concmd("amx_scenario_vote", "CommandMapVote", ADMIN_CFG, "立即发起可视化选图投票", 0);
    register_concmd("amx_scenario_finish", "CommandFinish", ADMIN_CFG, "<0=留图游玩|1=换图|2=同图重玩|3=投票换图>", 0);
    register_concmd("amx_scenario_nextmap", "CommandNextMap", ADMIN_CFG, "<地图名> 设置通关后的目标地图", 0);
    register_clcmd("amx_scenario_give", "CommandGiveWeapon", ADMIN_CFG, "给予玩家 CSOL 或 CoF 武器", 0);
    register_clcmd("amx_enchant_give", "CommandEnchantDebug", ADMIN_CFG, "<槽位> <附魔编号> [等级] [觉醒分支]", 0);
    register_clcmd("amx_enchant_level", "CommandEnchantDebug", ADMIN_CFG, "<槽位> 提升附魔等级", 0);
    register_clcmd("amx_enchant_core", "CommandEnchantDebug", ADMIN_CFG, "脚下生成觉醒晶核", 0);
    register_clcmd("csol_custom_value", "CommandCustomValue", -1, "", 0);
    g_FinishAction = get_cvar_pointer("csol_scenario_finish_action");
    g_NextMap = get_cvar_pointer("csol_scenario_nextmap");
    g_LootCoinsEnabled = get_cvar_pointer("csol_custom_loot_coins");
    g_NightEquipmentEnabled = get_cvar_pointer("csol_custom_night_equipment");
    g_AmmoRefillEnabled = get_cvar_pointer("csol_custom_ammo_refill");
    g_AmmoRefillPrice = get_cvar_pointer("csol_custom_ammo_refill_price");
    for (new i; i < sizeof g_NightEquipmentPrices; i++)
        g_NightEquipmentPrices[i] = get_cvar_pointer(g_NightEquipmentPriceCvars[i]);
    if (!g_FinishAction || !g_NextMap || csol_scenario_admin_api_version() != 1 ||
        csol_scenario_replay_api_version() != 1 || csol_scenario_map_vote_api_version() != 1 ||
        csol_custom_api_version() != 1 || csol_admin_weapon_api_version() != 1)
        set_fail_state("服务端缺少大灾变管理接口，请更新配套 mp.dll 和 GoldCraft AMXX 模块");
}

RetireEnchantPage(id)
{
    if (g_EnchantPage[id] == EnchantAdmin && g_EnchantData[id][EPending])
        remove_task(TASK_ENCHANT_SAVE + id);
    g_EnchantPage[id] = EnchantNone;
}

CloseFinishMenu(id)
{
    ClearCustomInput(id);
    new menu = g_Menu[id];
    g_ShowingSettings[id] = false;
    g_Menu[id] = -1;
    RetireEnchantPage(id);
    // Destroy may synchronously cancel a displayed menu. Drop ownership first
    // so that its handler cannot destroy this same menu a second time.
    if (menu != -1) menu_destroy(menu);
}

public client_disconnected(id)
{
    g_EnchantChoice[id][0] = g_EnchantChoice[id][1] = EnchantNone;
    g_EnchantSelected[id] = g_EnchantHand[id] = g_EnchantPopupUserid[id] = 0;
    g_PreviewFrom[id] = g_PreviewIndex[id] = g_PreviewMode[id] = 0;
    ClearCustomInput(id);
    ClearCustomPending(id);
    CloseFinishMenu(id);
}

public plugin_end()
{
    for (new id = 1; id < sizeof g_Menu; id++)
    {
        ClearCustomInput(id);
        ClearCustomPending(id);
        CloseFinishMenu(id);
    }
}

public plugin_cfg()
{
    g_BallotState = get_xvar_id(DIFFICULTY_BALLOT_STATE);
    if (ScenarioActive() && is_plugin_loaded("Menus Front-End") != -1)
        AddMenuItem("大灾变管理", "amx_scenario_menu", ADMIN_CFG, PLUGIN_NAME);
}

bool:ScenarioActive()
{
    return csol_game_mode_api_version() == 1 && csol_game_mode_current() == _:CSOL_MODE_SCENARIO;
}

public CommandChooseTeam(id)
{
    // Retain the native M binding and initial selection in every mode.
    if (!ScenarioJoined(id))
        return PLUGIN_CONTINUE;
    if (g_BallotState >= 0 && get_xvar_num(g_BallotState) > 0) return PLUGIN_HANDLED;
    ClearCustomInput(id);
    ShowPlayerMenu(id);
    return PLUGIN_HANDLED;
}

bool:ScenarioJoined(id)
{
    return id >= 1 && id <= 32 && is_user_connected(id) && ScenarioActive() &&
        get_member(id, m_iJoiningState) == JOINED;
}

bool:Administrator(id, userid = 0)
{
    return ScenarioJoined(id) && (get_user_flags(id) & ADMIN_CFG) &&
        (!userid || get_user_userid(id) == userid);
}

ShowPlayerMenu(id)
{
    if (!ScenarioJoined(id)) return;
    CloseFinishMenu(id);
    new menu = menu_create("大灾变^n玩家功能", "PlayerMenuHandler");
    // Keep the original menu ID and 0-to-close layout. The second title line
    // coincides with the stock account row on the scenario HUD.
    menu_setprop(menu, MPROP_TITLE, "大灾变    玩家功能^n");
    new balance[24];
    if (g_LootCoinsEnabled && get_pcvar_float(g_LootCoinsEnabled) == 1.0)
    {
        new title[64];
        if (csol_scenario_coin_balance(id, balance, charsmax(balance)))
        {
            formatex(title, charsmax(title), "大灾变    战利品金币  %s^n", balance);
            menu_setprop(menu, MPROP_TITLE, title);
        }
        else
            menu_setprop(menu, MPROP_TITLE, "大灾变    金币余额读取中^n");
    }
    g_Menu[id] = menu;
    g_MenuUserid[id] = get_user_userid(id);
    menu_additem(menu, "购买系统", "0");
    EnchantEntryItem(id, menu, balance);
    if (Administrator(id)) menu_additem(menu, "管理员菜单", "2");
    if (g_BallotState >= 0 && get_xvar_num(g_BallotState) == 0 && AdjustableDifficulty())
        menu_additem(menu, "发起难度投票", "v");
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
    menu_display(id, menu);
}

public PlayerMenuHandler(id, menu, item)
{
    if (id < 1 || id > 32 || g_Menu[id] != menu) return PLUGIN_HANDLED;
    new userid = g_MenuUserid[id], value[4], access, callback;
    new bool:hasItem = item >= 0 && menu_item_getinfo(menu, item, access, value, charsmax(value), _, _, callback);
    g_Menu[id] = -1;
    menu_destroy(menu);
    if (!hasItem || !ScenarioJoined(id) || get_user_userid(id) != userid) return PLUGIN_HANDLED;
    if (equal(value, "2"))
    {
        if (Administrator(id, userid)) ShowFinishMenu(id);
        return PLUGIN_HANDLED;
    }
    if (equal(value, "v")) amxclient_cmd(id, DIFFICULTY_BALLOT_COMMAND);
    else if (equal(value, "0")) ShowPurchaseMenu(id);
    else if (equal(value, "e")) ShowEnchant(id, g_EnchantSelected[id], EnchantEntry);
    return PLUGIN_HANDLED;
}

ReadPurchasePrice(cvar)
{
    if (!cvar) return -1;
    new Float:value = get_pcvar_float(cvar);
    if (!(0.0 <= value <= 32000.0)) return -1;
    new price = floatround(value);
    return float(price) == value ? price : -1;
}

AddPurchaseOffer(menu, const name[], const offer[], price)
{
    new label[80], info[32];
    formatex(label, charsmax(label), "%s  $%d", name, price);
    formatex(info, charsmax(info), "%s %d", offer, price);
    menu_additem(menu, label, info);
}

ShowPurchaseMenu(id)
{
    new menu = menu_create("大灾变^n购买系统", "PurchaseMenuHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = get_user_userid(id);
    menu_setprop(menu, MPROP_TITLE, "^n大灾变    购买系统");
    if (ClassicDifficulty())
        menu_additem(menu, "武器商店（可用现金升级生命和攻击）", "weapons");
    else
        menu_additem(menu, "武器商店（购买区内按难度解锁 CSOL 枪械）", "weapons");
    menu_additem(menu, "神秘盲盒  200 战利品金币（奖池暂未开放）", "mystery");

    if (g_AmmoRefillEnabled && get_pcvar_float(g_AmmoRefillEnabled) == 1.0)
    {
        new price = ReadPurchasePrice(g_AmmoRefillPrice);
        if (price >= 0) AddPurchaseOffer(menu, "补满主副武器弹药", "csol_ammo_refill", price);
    }
    if (g_NightEquipmentEnabled && get_pcvar_float(g_NightEquipmentEnabled) == 1.0)
        menu_additem(menu, "夜晚照明装备", "lighting");
    menu_setprop(menu, MPROP_PERPAGE, 0);
    menu_setprop(menu, MPROP_EXIT, MEXIT_FORCE);
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
    menu_display(id, menu);
}

ShowNightEquipmentMenu(id)
{
    new menu = menu_create("大灾变^n夜晚照明装备", "PurchaseMenuHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = get_user_userid(id);
    for (new i; i < sizeof g_NightEquipmentAliases; i++)
    {
        new price = ReadPurchasePrice(g_NightEquipmentPrices[i]);
        if (price >= 0) AddPurchaseOffer(menu, g_NightEquipmentNames[i], g_NightEquipmentAliases[i], price);
    }
    menu_additem(menu, "返回购买系统", "purchase");
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
    menu_display(id, menu);
}

public PurchaseMenuHandler(id, menu, item)
{
    if (id < 1 || id > 32 || g_Menu[id] != menu) return PLUGIN_HANDLED;
    new userid = g_MenuUserid[id], info[32], access, callback;
    new bool:hasItem = item >= 0 && menu_item_getinfo(menu, item, access, info, charsmax(info), _, _, callback);
    g_Menu[id] = -1;
    menu_destroy(menu);
    if (!hasItem || !ScenarioJoined(id) || get_user_userid(id) != userid) return PLUGIN_HANDLED;
    if (equal(info, "weapons") || equal(info, "mystery"))
    {
        engclient_cmd(id, equal(info, "weapons") ? "csol_weapon_shop" : "csol_mystery_box");
        return PLUGIN_HANDLED;
    }
    if (equal(info, "lighting"))
    {
        if (g_NightEquipmentEnabled && get_pcvar_float(g_NightEquipmentEnabled) == 1.0)
            ShowNightEquipmentMenu(id);
        return PLUGIN_HANDLED;
    }
    if (equal(info, "purchase"))
    {
        ShowPurchaseMenu(id);
        return PLUGIN_HANDLED;
    }
    new offer[24], quote[8];
    if (parse(info, offer, charsmax(offer), quote, charsmax(quote)) != 2) return PLUGIN_HANDLED;
    if (equal(offer, "csol_ammo_refill"))
    {
        engclient_cmd(id, "csol_ammo_refill", quote);
        return PLUGIN_HANDLED;
    }
    for (new i; i < sizeof g_NightEquipmentAliases; i++)
        if (equal(offer, g_NightEquipmentAliases[i]))
        {
            engclient_cmd(id, "csol_light", offer, quote);
            return PLUGIN_HANDLED;
        }
    return PLUGIN_HANDLED;
}

bool:MapNameValid(const name[])
{
    new length = strlen(name);
    if (length < 1 || length > 63) return false;
    for (new i; i < length; i++)
    {
        new c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

public CommandGiveWeapon(id, level, cid)
{
    if (!cmd_access(id, level, cid, 1)) return PLUGIN_HANDLED;
    if (Administrator(id)) ShowGiveTargetMenu(id);
    return PLUGIN_HANDLED;
}

bool:GiveTargetCurrent(target, userid)
{
    return target >= 1 && target <= 32 && is_user_alive(target) &&
        get_user_userid(target) == userid && get_member(target, m_iTeam) == TEAM_CT;
}

AddGiveTarget(menu, viewer, target)
{
    if (!is_user_alive(target) || get_member(target, m_iTeam) != TEAM_CT) return;
    new name[32], label[72], data[24];
    get_user_name(target, name, charsmax(name));
    if (target == viewer) formatex(label, charsmax(label), "自己：%s", name);
    else copy(label, charsmax(label), name);
    formatex(data, charsmax(data), "%d %d", target, get_user_userid(target));
    menu_additem(menu, label, data);
}

ShowGiveTargetMenu(id)
{
    if (!Administrator(id)) return;
    CloseFinishMenu(id);
    new menu = menu_create("给予武器^n选择接收玩家", "GiveTargetHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = get_user_userid(id);
    g_GiveTarget[id] = g_GiveUserid[id] = g_GiveGeneration[id] = 0;
    AddGiveTarget(menu, id, id);
    for (new target = 1; target <= MaxClients; target++)
        if (target != id) AddGiveTarget(menu, id, target);
    menu_setprop(menu, MPROP_PERPAGE, 7);
    menu_setprop(menu, MPROP_NEXTNAME, "下一页");
    menu_setprop(menu, MPROP_BACKNAME, "上一页");
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
    menu_display(id, menu);
}

public GiveTargetHandler(id, menu, item)
{
    if (id < 1 || id >= sizeof g_Menu || g_Menu[id] != menu) return PLUGIN_HANDLED;
    new actorUserid = g_MenuUserid[id], data[24], slotText[8], useridText[16];
    if (item >= 0) menu_item_getinfo(menu, item, _, data, charsmax(data));
    g_Menu[id] = -1;
    menu_destroy(menu);
    if (item < 0 || !Administrator(id, actorUserid)) return PLUGIN_HANDLED;
    if (parse(data, slotText, charsmax(slotText), useridText, charsmax(useridText)) != 2)
        return PLUGIN_HANDLED;
    new target = str_to_num(slotText), userid = str_to_num(useridText);
    if (!GiveTargetCurrent(target, userid))
    {
        client_print(id, print_chat, "[大灾变] 该玩家当前无法接收武器，请重新选择。");
        ShowGiveTargetMenu(id);
        return PLUGIN_HANDLED;
    }
    ShowGiveWeaponMenu(id, target, userid);
    return PLUGIN_HANDLED;
}

ShowGiveWeaponMenu(id, target, userid, page = 0)
{
    if (!Administrator(id) || !GiveTargetCurrent(target, userid)) return;
    new actorUserid = get_user_userid(id), generation, count;
    if (!csol_admin_weapon_catalog(id, actorUserid, generation, count) || count <= 0)
    {
        client_print(id, print_chat, "[大灾变] 当前没有可发放的扩展武器。");
        return;
    }
    CloseFinishMenu(id);
    new name[32], title[128];
    get_user_name(target, name, charsmax(name));
    formatex(title, charsmax(title), "给予武器 → %s^nCSOL / CoF", name);
    new menu = menu_create(title, "GiveWeaponHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = actorUserid;
    g_GiveTarget[id] = target;
    g_GiveUserid[id] = userid;
    g_GiveGeneration[id] = generation;
    for (new index; index < count; index++)
    {
        new weapon, label[128], data[16];
        if (!csol_admin_weapon_read(id, actorUserid, generation, index, weapon, label, charsmax(label)))
        {
            CloseFinishMenu(id);
            client_print(id, print_chat, "[大灾变] 武器列表已变化，请重新打开。");
            return;
        }
        num_to_str(weapon, data, charsmax(data));
        menu_additem(menu, label, data);
    }
    menu_setprop(menu, MPROP_PERPAGE, 7);
    menu_setprop(menu, MPROP_NEXTNAME, "下一页");
    menu_setprop(menu, MPROP_BACKNAME, "上一页");
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
    menu_display(id, menu, min(page, (count - 1) / 7));
}

public GiveWeaponHandler(id, menu, item)
{
    if (id < 1 || id >= sizeof g_Menu || g_Menu[id] != menu) return PLUGIN_HANDLED;
    new actorUserid = g_MenuUserid[id], target = g_GiveTarget[id], userid = g_GiveUserid[id];
    new generation = g_GiveGeneration[id], data[16], label[128];
    if (item >= 0) menu_item_getinfo(menu, item, _, data, charsmax(data), label, charsmax(label));
    g_Menu[id] = -1;
    menu_destroy(menu);
    if (item < 0 || !Administrator(id, actorUserid)) return PLUGIN_HANDLED;
    if (!GiveTargetCurrent(target, userid))
    {
        client_print(id, print_chat, "[大灾变] 接收玩家已离开或阵亡，请重新选择。");
        ShowGiveTargetMenu(id);
        return PLUGIN_HANDLED;
    }
    if (csol_admin_weapon_give(id, actorUserid, generation, target, userid, str_to_num(data)))
        client_print(id, print_chat, "[大灾变] 已发放：%s。", label);
    else client_print(id, print_chat, "[大灾变] 发放失败，武器暂不可用或本局状态已变化。");
    ShowGiveWeaponMenu(id, target, userid, item / 7);
    return PLUGIN_HANDLED;
}

public CommandMenu(id, level, cid)
{
    if (!cmd_access(id, level, cid, 1)) return PLUGIN_HANDLED;
    if (!ScenarioActive())
    {
        console_print(id, "当前不是大灾变模式。");
        return PLUGIN_HANDLED;
    }
    if (!id)
    {
        console_print(id, "控制台可用 amx_scenario_vote 立即投票，或 amx_scenario_difficulty、amx_scenario_finish、amx_scenario_nextmap。");
        return PLUGIN_HANDLED;
    }
    ShowFinishMenu(id);
    return PLUGIN_HANDLED;
}

ShowFinishMenu(id)
{
    if (!Administrator(id)) return;
    ClearCustomInput(id);
    CloseFinishMenu(id);
    new action[16], map[128], title[256];
    get_pcvar_string(g_FinishAction, action, charsmax(action));
    get_pcvar_string(g_NextMap, map, charsmax(map));
    if (!MapNameValid(map)) copy(map, charsmax(map), "地图名无效");
    new stateText[48];
    if (equal(action, "0")) copy(stateText, charsmax(stateText), "留在本图游玩");
    else if (equal(action, "1")) copy(stateText, charsmax(stateText), "切换目标地图");
    else if (equal(action, "2")) copy(stateText, charsmax(stateText), "同图重新挑战");
    else if (equal(action, "3")) copy(stateText, charsmax(stateText), "投票选择下一张地图");
    else copy(stateText, charsmax(stateText), "设置无效，将留图游玩");
    formatex(title, charsmax(title), "大灾变管理^n通关：%s^n目标：%s^n通关策略在结算等待结束时生效", stateText, map);
    new menu = menu_create(title, "FinishMenuHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = get_user_userid(id);
    new active, requested, maximum, mapId;
    g_MenuMap[id] = DifficultyInfo(active, requested, maximum, mapId) ? mapId : 0;
    menu_additem(menu, "通关后留在本图游玩");
    menu_additem(menu, "通关后切换目标地图");
    menu_additem(menu, "通关后重新挑战本图");
    menu_additem(menu, "查看目标地图设置命令");
    if (g_MenuMap[id] && !maximum && active)
    {
        new gradeText[96];
        formatex(gradeText, charsmax(gradeText), "挑战难度（固定为%s）", g_DifficultyNames[active]);
        menu_additem(menu, gradeText);
        menu_additem(menu, "立即重玩本图（保持挑战难度）");
    }
    else if (g_MenuMap[id] && !maximum)
    {
        menu_additem(menu, "经典难度（由地图决定）");
        menu_additem(menu, "立即重玩本图（经典难度）");
    }
    else
    {
        menu_additem(menu, "大灾变难度（下次重玩生效）");
        menu_additem(menu, "立即重玩本图（应用待用难度）");
    }
    menu_additem(menu, "通关后投票切换地图（默认）");
    menu_additem(menu, "立即发起选图投票");
    menu_additem(menu, "持久玩法设置（JSON / 可反复开关）");
    if (is_plugin_loaded("Scenario Creature Placement") != -1)
        menu_additem(menu, "模型生成测试");
    menu_additem(menu, "给予武器（CSOL / CoF）", "weapon_give");
    new enchant[CsolEnchantState];
    if (csol_enchant_read(id, g_MenuUserid[id], 1, enchant))
        menu_additem(menu, "弹药附魔管理", "enchant");
    menu_setprop(menu, MPROP_PERPAGE, 7);
    menu_setprop(menu, MPROP_NEXTNAME, "下一页");
    menu_setprop(menu, MPROP_BACKNAME, "上一页");
    menu_setprop(menu, MPROP_EXIT, MEXIT_FORCE);
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
    menu_display(id, menu);
}

public FinishMenuHandler(id, menu, item)
{
    if (id < 1 || id >= sizeof g_Menu || g_Menu[id] != menu) return PLUGIN_HANDLED;
    new mapId = g_MenuMap[id], userid = g_MenuUserid[id], action[16];
    if (item >= 0) menu_item_getinfo(menu, item, _, action, charsmax(action));
    g_Menu[id] = -1;
    menu_destroy(menu);
    // Menu access can change while the menu is open. Never trust the earlier
    // command check or let a disconnected client/other mode submit a change.
    if (item < 0 || !Administrator(id, userid))
        return PLUGIN_HANDLED;
    if (equal(action, "enchant"))
    {
        ShowEnchant(id, g_EnchantSelected[id], EnchantAdmin);
        return PLUGIN_HANDLED;
    }
    if (equal(action, "weapon_give"))
    {
        ShowGiveTargetMenu(id);
        return PLUGIN_HANDLED;
    }
    switch (item)
    {
        case 0: set_pcvar_string(g_FinishAction, "0");
        case 1: set_pcvar_string(g_FinishAction, "1");
        case 2: set_pcvar_string(g_FinishAction, "2");
        case 6: set_pcvar_string(g_FinishAction, "3");
        case 3:
        {
            client_print(id, print_chat, "[大灾变] 控制台：amx_scenario_nextmap <地图名>，目标须为已接入的灾变地图。");
            ShowFinishMenu(id);
            return PLUGIN_HANDLED;
        }
        case 4:
        {
            ShowDifficultyMenu(id);
            return PLUGIN_HANDLED;
        }
        case 5:
        {
            SubmitReplay(id, mapId);
            return PLUGIN_HANDLED;
        }
        case 7:
        {
            SubmitMapVote(id, mapId);
            return PLUGIN_HANDLED;
        }
        case 8:
        {
            ShowCustomSettings(id);
            return PLUGIN_HANDLED;
        }
        case 9:
        {
            amxclient_cmd(id, "amx_creature_test");
            return PLUGIN_HANDLED;
        }
        default: return PLUGIN_HANDLED;
    }
    log_amx("管理员 %d 修改大灾变通关策略，菜单选项 %d", get_user_userid(id), item);
    client_print(id, print_chat, "[大灾变] 设置已保存到当前服务器；将在通关结算等待结束时读取。");
    ShowFinishMenu(id);
    return PLUGIN_HANDLED;
}

bool:DifficultyInfo(&active, &requested, &maximum, &mapId)
{
    if (!ScenarioActive() || !csol_scenario_difficulty_info(active, requested, maximum, mapId) || mapId <= 0)
        return false;
    if (!maximum) return active == requested && active >= 0 && active < sizeof g_DifficultyNames;
    return maximum >= 1 && maximum < sizeof g_DifficultyNames
        && active >= 1 && active <= maximum && requested >= 0 && requested <= maximum;
}

bool:ClassicDifficulty()
{
    new active, requested, maximum, mapId;
    return DifficultyInfo(active, requested, maximum, mapId) && !maximum && !active;
}

bool:AdjustableDifficulty()
{
    new active, requested, maximum, mapId;
    return DifficultyInfo(active, requested, maximum, mapId) && maximum > 0;
}

ShowDifficultyMenu(id)
{
    if (!Administrator(id)) return;
    new active, requested, maximum, mapId;
    if (!DifficultyInfo(active, requested, maximum, mapId))
    {
        client_print(id, print_chat, "[大灾变] 当前地图难度资源尚未就绪，暂时无法设置。");
        return;
    }
    if (!maximum)
    {
        if (active) client_print(id, print_chat, "[大灾变] 本挑战固定为%s，无法改档。", g_DifficultyNames[active]);
        else client_print(id, print_chat, "[大灾变] 经典难度由地图决定。可在房间设置中切换为现代难度。");
        ShowFinishMenu(id);
        return;
    }
    CloseFinishMenu(id);
    new title[256], pending[48];
    if (requested) copy(pending, charsmax(pending), g_DifficultyNames[requested]);
    else copy(pending, charsmax(pending), "待用设置无效");
    formatex(title, charsmax(title), "大灾变难度^n当前：%s^n待用：%s^n选择后在管理页重玩本图即可生效",
        g_DifficultyNames[active], pending);
    new menu = menu_create(title, "DifficultyMenuHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = get_user_userid(id);
    g_MenuMap[id] = mapId;
    new label[96], value[4];
    for (new difficulty = 1; difficulty <= maximum; difficulty++)
    {
        formatex(label, charsmax(label), "%s%s%s", g_DifficultyNames[difficulty],
            difficulty == active ? " [当前]" : "", difficulty == requested ? " [待用]" : "");
        num_to_str(difficulty, value, charsmax(value));
        menu_additem(menu, label, value);
    }
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
    menu_display(id, menu);
}

public DifficultyMenuHandler(id, menu, item)
{
    if (id < 1 || id >= sizeof g_Menu || g_Menu[id] != menu) return PLUGIN_HANDLED;
    new value[4], access, callback;
    new bool:hasItem = item >= 0 && menu_item_getinfo(menu, item, access, value, charsmax(value), _, _, callback);
    new mapId = g_MenuMap[id], userid = g_MenuUserid[id];
    g_Menu[id] = -1;
    menu_destroy(menu);
    if (!hasItem || !Administrator(id, userid))
        return PLUGIN_HANDLED;
    new difficulty = str_to_num(value);
    if (!csol_scenario_difficulty_request(mapId, difficulty))
        client_print(id, print_chat, "[大灾变] 难度设置未生效：地图状态已改变或该档位不可用，请重新打开菜单。");
    else
    {
        log_amx("管理员 %d 设置地图 %d 的待用难度为 %d", get_user_userid(id), mapId, difficulty);
        client_print(id, print_chat, "[大灾变] 待用难度已设置；选择“立即重玩本图”后生效，无需重新载图。");
    }
    ShowDifficultyMenu(id);
    return PLUGIN_HANDLED;
}

public CommandDifficulty(id, level, cid)
{
    if (!cmd_access(id, level, cid, 1)) return PLUGIN_HANDLED;
    new active, requested, maximum, mapId;
    if (!DifficultyInfo(active, requested, maximum, mapId))
    {
        console_print(id, "当前不是大灾变，或地图难度资源尚未就绪。");
        return PLUGIN_HANDLED;
    }
    if (!maximum)
    {
        if (active) console_print(id, "本挑战固定为%s，无法改档。", g_DifficultyNames[active]);
        else console_print(id, "本房间为经典难度，按原地图配置运行，无可调整档位。");
        return PLUGIN_HANDLED;
    }
    if (read_argc() == 1)
    {
        if (id) ShowDifficultyMenu(id);
        else console_print(id, "当前难度 %d，待用难度 %d（0表示无效），本图允许 1..%d；用 amx_scenario_difficulty <编号> 设置。", active, requested, maximum);
        return PLUGIN_HANDLED;
    }
    new value[32];
    read_argv(1, value, charsmax(value));
    if (read_argc() != 2 || value[0] < '1' || value[0] > '7' || value[1] ||
        !csol_scenario_difficulty_request(mapId, value[0] - '0'))
    {
        console_print(id, "设置未生效；本图只允许 1..%d 的单个整数难度编号。", maximum);
        return PLUGIN_HANDLED;
    }
    log_amx("管理员 %d 设置地图 %d 的待用难度为 %s", id ? get_user_userid(id) : 0, mapId, value);
    console_print(id, "待用难度已设为 %s；用 amx_scenario_replay 重玩本图后生效，无需重新载图。", g_DifficultyNames[value[0] - '0']);
    return PLUGIN_HANDLED;
}

SubmitReplay(id, mapId)
{
    if (!mapId || !csol_scenario_replay(mapId))
    {
        console_print(id, "无法重玩：地图状态已改变、难度资源无效或已有重玩请求。");
        if (id) client_print(id, print_chat, "[大灾变] 重玩请求未接受，请重新打开管理菜单。");
        return;
    }
    new active, requested, maximum, currentMap;
    if (DifficultyInfo(active, requested, maximum, currentMap) && currentMap == mapId && !maximum && active)
    {
        log_amx("管理员 %d 请求按挑战难度 %d 重玩地图 %d", id ? get_user_userid(id) : 0, active, mapId);
        client_print(0, print_chat, "[大灾变] 管理员已请求按固定难度%s重新挑战本图。", g_DifficultyNames[active]);
        return;
    }
    if (ClassicDifficulty())
    {
        log_amx("管理员 %d 请求按经典难度重玩地图 %d", id ? get_user_userid(id) : 0, mapId);
        client_print(0, print_chat, "[大灾变] 管理员已请求按经典难度重新挑战本图。");
        return;
    }
    log_amx("管理员 %d 请求按待用难度重玩地图 %d", id ? get_user_userid(id) : 0, mapId);
    console_print(id, "已请求重玩当前地图，服务端将在安全帧重置关卡、资金与升级。");
    client_print(0, print_chat, "[大灾变] 管理员已请求按待用难度重新挑战本图。");
}

public CommandReplay(id, level, cid)
{
    if (!cmd_access(id, level, cid, 1)) return PLUGIN_HANDLED;
    new active, requested, maximum, mapId;
    if (!DifficultyInfo(active, requested, maximum, mapId))
    {
        console_print(id, "当前不是已就绪的大灾变地图。");
        return PLUGIN_HANDLED;
    }
    SubmitReplay(id, mapId);
    return PLUGIN_HANDLED;
}

SubmitMapVote(id, mapId)
{
    if (!mapId || !csol_scenario_map_vote(mapId))
    {
        console_print(id, "无法发起投票：地图尚未就绪、状态已改变，或已有投票／重玩请求。");
        if (id) client_print(id, print_chat, "[大灾变] 选图投票请求未接受，请重新打开管理菜单。");
        return;
    }
    log_amx("管理员 %d 请求立即发起地图 %d 的选图投票", id ? get_user_userid(id) : 0, mapId);
    console_print(id, "选图投票请求已接受，服务端将在安全帧检查候选地图并发起投票。");
    client_print(0, print_chat, "[大灾变] 管理员已请求发起选图投票。");
}

public CommandMapVote(id, level, cid)
{
    if (!cmd_access(id, level, cid, 1)) return PLUGIN_HANDLED;
    if (read_argc() != 1)
    {
        console_print(id, "用法：amx_scenario_vote（无需参数）。");
        return PLUGIN_HANDLED;
    }
    if (id && (id < 1 || id > 32 || !is_user_connected(id))) return PLUGIN_HANDLED;
    new active, requested, maximum, mapId;
    if (!DifficultyInfo(active, requested, maximum, mapId))
    {
        console_print(id, "当前不是已就绪的大灾变地图。");
        return PLUGIN_HANDLED;
    }
    // Destroy can synchronously call a menu handler. Capture mapId before it,
    // then recheck access; the service rejects a stale map or duplicate vote.
    if (id) CloseFinishMenu(id);
    if (!ScenarioActive() || (id && (!is_user_connected(id) || !(get_user_flags(id) & ADMIN_CFG))))
        return PLUGIN_HANDLED;
    SubmitMapVote(id, mapId);
    return PLUGIN_HANDLED;
}

public CommandFinish(id, level, cid)
{
    if (!cmd_access(id, level, cid, 2)) return PLUGIN_HANDLED;
    if (!ScenarioActive()) { console_print(id, "当前不是大灾变模式。"); return PLUGIN_HANDLED; }
    new action[64];
    read_argv(1, action, charsmax(action));
    if (!equal(action, "0") && !equal(action, "1") && !equal(action, "2") && !equal(action, "3"))
    {
        console_print(id, "仅允许 0（留图游玩）、1（切换目标地图）、2（同图重玩）或 3（投票换图）。");
        return PLUGIN_HANDLED;
    }
    set_pcvar_string(g_FinishAction, action);
    log_amx("管理员 %d 设置 csol_scenario_finish_action=%s", id ? get_user_userid(id) : 0, action);
    console_print(id, "通关策略已设置为 %s，将在结算等待结束时读取。", action);
    return PLUGIN_HANDLED;
}

public CommandNextMap(id, level, cid)
{
    if (!cmd_access(id, level, cid, 2)) return PLUGIN_HANDLED;
    if (!ScenarioActive()) { console_print(id, "当前不是大灾变模式。"); return PLUGIN_HANDLED; }
    new map[128];
    read_argv(1, map, charsmax(map));
    if (!MapNameValid(map) || !is_map_valid(map))
    {
        console_print(id, "地图不存在或名称无效；请填写不含路径及扩展名的地图名（最多 63 字符）。");
        return PLUGIN_HANDLED;
    }
    // C++ checks the scenario catalog and implemented gameplay at completion.
    // This command does not run changelevel or parse any gameplay resources.
    set_pcvar_string(g_NextMap, map);
    log_amx("管理员 %d 设置 csol_scenario_nextmap=%s", id ? get_user_userid(id) : 0, map);
    console_print(id, "目标已设置为 %s；通关时服务端将验证灾变支持。此命令不立即换图。", map);
    return PLUGIN_HANDLED;
}

ClearCustomInput(id)
{
    g_InputUserid[id] = 0;
    g_InputRevision[id] = 0;
    g_InputSetting[id] = -1;
    g_InputKey[id][0] = 0;
}

ClearCustomPending(id)
{
    g_PendingUserid[id] = 0;
    g_PendingRevision[id] = 0;
    remove_task(TASK_CUSTOM_SAVE + id);
}

bool:CustomInfo(&revision, &count, &busy, &result, error[], length)
{
    return csol_custom_info(revision, count, busy, result, error, length) &&
        revision > 0 && count > 0 && count <= 128;
}

CustomName(index, const key[], output[], length)
{
    if (index >= 0 && index < sizeof g_CustomKeys && equal(key, g_CustomKeys[index]))
    {
        copy(output, length, g_CustomNames[index]);
        return;
    }
    for (new i; i < sizeof g_CustomKeys; i++)
    {
        if (!equal(key, g_CustomKeys[i])) continue;
        copy(output, length, g_CustomNames[i]);
        return;
    }
    copy(output, min(length, 24), key);
}

CustomExplain(id, const key[], const comment[])
{
    console_print(id, "[大灾变] %s", key);
    new offset, total = strlen(comment), line[128];
    while (offset < total)
    {
        new length = min(total - offset, 120);
        // The provider validates UTF8. End every console message at a complete
        // codepoint; long explanations never occupy the native menu buffer.
        while (offset + length < total && length > 0 && (comment[offset + length] & 0xC0) == 0x80) length--;
        if (!length) break;
        copy(line, length, comment[offset]);
        console_print(id, "%s", line);
        offset += length;
    }
}

// Keep the historical JSON keys and provider indices for existing servers.
// The retired supply tables no longer have a purchase command.
bool:RetiredSupplySetting(const key[])
{
    return equal(key, "blind_box") || equal(key, "blind_box_price_1") ||
        equal(key, "blind_box_price_2") || equal(key, "blind_box_price_3");
}

ShowCustomSettings(id, page = 0, focusIndex = -1)
{
    if (!Administrator(id)) return;
    ClearCustomInput(id);
    new revision, count, busy, result, error[256];
    if (!CustomInfo(revision, count, busy, result, error, charsmax(error)))
    {
        client_print(id, print_chat, "[大灾变] 持久配置尚未就绪：%s", error);
        return;
    }
    new userid = get_user_userid(id);
    CloseFinishMenu(id);
    new title[128];
    formatex(title, charsmax(title), "持久玩法设置  修订 %d^n%s  *换图生效", revision,
        busy ? "正在保存" : "点击编辑");
    new menu = menu_create(title, "CustomSettingsHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = userid;
    g_MenuRevision[id] = revision;
    new key[64], comment[512], type, nextMap, available, Float:value, Float:minimum, Float:maximum;
    new label[96], name[40], number[12], visibleCount;
    for (new index; index < count; index++)
    {
        if (!csol_custom_read(index, key, charsmax(key), comment, charsmax(comment), type, value, minimum, maximum, nextMap, available) ||
            !Administrator(id, userid))
        {
            CloseFinishMenu(id);
            return;
        }
        if (RetiredSupplySetting(key)) continue;
        if (index == focusIndex) page = visibleCount / CustomItemsPerPage;
        ++visibleCount;
        CustomName(index, key, name, charsmax(name));
        if (type == CSOL_CUSTOM_BOOLEAN)
            formatex(label, charsmax(label), "[%s] %s%s", value == 0.0 ? "关闭" : "开启", name, nextMap ? " *" : "");
        else if (available)
            formatex(label, charsmax(label), "%s：%.3f%s", name, value, nextMap ? " *" : "");
        else formatex(label, charsmax(label), "%s：未设置%s", name, nextMap ? " *" : "");
        num_to_str(index, number, charsmax(number));
        menu_additem(menu, label, number);
    }
    new finalRevision, finalCount, finalBusy, finalResult;
    if (!CustomInfo(finalRevision, finalCount, finalBusy, finalResult, error, charsmax(error)) ||
        finalRevision != revision || finalCount != count || !Administrator(id, userid))
    {
        CloseFinishMenu(id);
        client_print(id, print_chat, "[大灾变] 设置已更新，请重新打开持久设置页。");
        return;
    }
    menu_setprop(menu, MPROP_EXITNAME, "返回管理");
    menu_setprop(menu, MPROP_PERPAGE, CustomItemsPerPage);
    menu_setprop(menu, MPROP_BACKNAME, "上一页");
    menu_setprop(menu, MPROP_NEXTNAME, "下一页");
    if (!visibleCount)
    {
        CloseFinishMenu(id);
        return;
    }
    page = clamp(page, 0, (visibleCount - 1) / CustomItemsPerPage);
    g_ShowingSettings[id] = true;
    menu_display(id, menu, page);
}

public CustomSettingsHandler(id, menu, item)
{
    if (id < 1 || id > 32 || g_Menu[id] != menu) return PLUGIN_HANDLED;
    g_ShowingSettings[id] = false;
    new userid = g_MenuUserid[id], revision = g_MenuRevision[id];
    new number[12], access, callback;
    new bool:hasItem = item >= 0 && menu_item_getinfo(menu, item, access, number, charsmax(number), _, _, callback);
    g_Menu[id] = -1;
    menu_destroy(menu);
    if (!Administrator(id, userid)) return PLUGIN_HANDLED;
    if (!hasItem)
    {
        ShowFinishMenu(id);
        return PLUGIN_HANDLED;
    }
    ShowCustomEntry(id, str_to_num(number), revision);
    return PLUGIN_HANDLED;
}

ShowCustomEntry(id, index, expectedRevision)
{
    if (!Administrator(id)) return;
    new revision, count, busy, result, error[256];
    if (!CustomInfo(revision, count, busy, result, error, charsmax(error))) return;
    if (revision != expectedRevision || index < 0 || index >= count)
    {
        client_print(id, print_chat, "[大灾变] 菜单已过时，已刷新当前设置。");
        ShowCustomSettings(id);
        return;
    }
    new key[64], comment[512], type, nextMap, available, Float:value, Float:minimum, Float:maximum;
    new userid = get_user_userid(id);
    if (!csol_custom_read(index, key, charsmax(key), comment, charsmax(comment), type, value, minimum, maximum, nextMap, available) ||
        !Administrator(id, userid)) return;
    CustomExplain(id, key, comment);
    if (type == CSOL_CUSTOM_BOOLEAN)
    {
        SubmitCustomEdit(id, userid, revision, index, value == 0.0 ? 1.0 : 0.0);
        return;
    }
    if (type != CSOL_CUSTOM_INTEGER && type != CSOL_CUSTOM_REAL) return;
    new title[192], current[32], name[40];
    CustomName(index, key, name, charsmax(name));
    if (available) formatex(current, charsmax(current), "%.6f", value);
    else copy(current, charsmax(current), "尚未设置");
    formatex(title, charsmax(title), "%s^n当前：%s^n范围：%.3f..%.3f^n%s^n详细说明已输出到控制台", name, current, minimum, maximum,
        nextMap ? "*换图后生效" : "保存后生效");
    CloseFinishMenu(id);
    new menu = menu_create(title, "CustomEntryHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = userid;
    g_MenuRevision[id] = revision;
    new number[12]; num_to_str(index, number, charsmax(number));
    menu_additem(menu, type == CSOL_CUSTOM_INTEGER ? "输入整数" : "输入数值（普通小数）", number);
    menu_setprop(menu, MPROP_EXITNAME, "返回设置");
    menu_display(id, menu);
}

public CustomEntryHandler(id, menu, item)
{
    if (id < 1 || id > 32 || g_Menu[id] != menu) return PLUGIN_HANDLED;
    new userid = g_MenuUserid[id], revision = g_MenuRevision[id];
    new number[12], access, callback;
    // The only detail row carries the provider index even when Back was selected.
    new bool:hasEntry = menu_item_getinfo(menu, 0, access, number, charsmax(number), _, _, callback) != 0;
    g_Menu[id] = -1;
    menu_destroy(menu);
    if (!Administrator(id, userid)) return PLUGIN_HANDLED;
    new index = hasEntry ? str_to_num(number) : -1;
    if (!hasEntry || item != 0) { ShowCustomSettings(id, 0, index); return PLUGIN_HANDLED; }
    new currentRevision, count, busy, result, error[256];
    if (!CustomInfo(currentRevision, count, busy, result, error, charsmax(error)) || currentRevision != revision ||
        index < 0 || index >= count || busy)
    {
        client_print(id, print_chat, "[大灾变] 当前设置正在保存或菜单已过时，请重新选择。");
        ShowCustomSettings(id, 0, index);
        return PLUGIN_HANDLED;
    }
    new key[64], comment[512], type, nextMap, available, Float:value, Float:minimum, Float:maximum;
    if (!csol_custom_read(index, key, charsmax(key), comment, charsmax(comment), type, value, minimum, maximum, nextMap, available) ||
        !Administrator(id, userid) || (type != CSOL_CUSTOM_INTEGER && type != CSOL_CUSTOM_REAL)) return PLUGIN_HANDLED;
    g_InputUserid[id] = userid;
    g_InputRevision[id] = revision;
    g_InputSetting[id] = index;
    g_InputType[id] = type;
    copy(g_InputKey[id], charsmax(g_InputKey[]), key);
    client_print(id, print_chat, "[大灾变] 输入 %s 的%s；提交时会重新核对权限和修订。", key,
        type == CSOL_CUSTOM_INTEGER ? "整数" : "普通小数");
    // Fixed command token, never a user key/value interpolated as commands.
    client_cmd(id, "messagemode csol_custom_value");
    return PLUGIN_HANDLED;
}

bool:CustomNumber(const text[], type, &Float:value)
{
    new length = strlen(text), digits, dots, integer;
    if (!length || length > 31) return false;
    for (new i; i < length; i++)
    {
        new c = text[i];
        if (c == '.' && type == CSOL_CUSTOM_REAL && !dots && i && i + 1 < length) { dots++; continue; }
        if (c < '0' || c > '9') return false;
        digits++;
        if (type == CSOL_CUSTOM_INTEGER)
        {
            new digit = c - '0';
            if (integer > (2147483647 - digit) / 10) return false;
            integer = integer * 10 + digit;
        }
    }
    if (!digits) return false;
    value = type == CSOL_CUSTOM_INTEGER ? float(integer) : str_to_float(text);
    if ((_:value & 0x7f800000) == 0x7f800000) return false;
    // The native ABI carries Float. Never silently round a typed integer.
    if (type == CSOL_CUSTOM_INTEGER && (value >= 2147483648.0 || floatround(value) != integer)) return false;
    return true;
}

public CommandCustomValue(id)
{
    if (id < 1 || id > 32) return PLUGIN_HANDLED;
    new userid = g_InputUserid[id], revision = g_InputRevision[id], index = g_InputSetting[id], type = g_InputType[id];
    new expectedKey[64]; copy(expectedKey, charsmax(expectedKey), g_InputKey[id]);
    ClearCustomInput(id);
    if (!userid || !Administrator(id, userid)) return PLUGIN_HANDLED;
    new text[128]; read_args(text, charsmax(text)); remove_quotes(text); trim(text);
    new Float:value;
    if (!CustomNumber(text, type, value))
    {
        client_print(id, print_chat, "[大灾变] 数值无效：只允许非负整数/普通小数；整数不可超范围或被Float舍入。");
        ShowCustomSettings(id, 0, index);
        return PLUGIN_HANDLED;
    }
    new currentRevision, count, busy, result, error[256];
    if (!CustomInfo(currentRevision, count, busy, result, error, charsmax(error)) || currentRevision != revision ||
        index < 0 || index >= count || busy)
    {
        client_print(id, print_chat, "[大灾变] 输入已过时或服务器正在保存，没有提交更改。");
        ShowCustomSettings(id, 0, index);
        return PLUGIN_HANDLED;
    }
    new key[64], comment[512], currentType, nextMap, available, Float:current, Float:minimum, Float:maximum;
    if (!csol_custom_read(index, key, charsmax(key), comment, charsmax(comment), currentType, current, minimum, maximum, nextMap, available) ||
        !equal(key, expectedKey) || currentType != type || !Administrator(id, userid)) return PLUGIN_HANDLED;
    if (!(value >= minimum && value <= maximum))
    {
        client_print(id, print_chat, "[大灾变] 数值不在当前允许范围，没有提交更改。");
        ShowCustomSettings(id, 0, index);
        return PLUGIN_HANDLED;
    }
    SubmitCustomEdit(id, userid, revision, index, value);
    return PLUGIN_HANDLED;
}

SubmitCustomEdit(id, userid, revision, index, Float:value)
{
    if (!Administrator(id, userid)) return;
    new result = csol_custom_edit(id, userid, revision, index, value);
    if (result == CSOL_CUSTOM_QUEUED || result == CSOL_CUSTOM_SAVED)
    {
        ClearCustomPending(id);
        g_PendingUserid[id] = userid; g_PendingRevision[id] = revision;
        g_PendingSetting[id] = index; g_PendingValue[id] = value; g_PendingPolls[id] = 0;
        client_print(id, print_chat, "[大灾变] %s，等待JSON落盘结果与修订核实；目前尚未确认永久保存。",
            result == CSOL_CUSTOM_QUEUED ? "更改已排队" : "服务已返回结果");
        set_task(0.25, "PollCustomSave", TASK_CUSTOM_SAVE + id);
    }
    else
    {
        new currentRevision, count, busy, status, error[256];
        CustomInfo(currentRevision, count, busy, status, error, charsmax(error));
        client_print(id, print_chat, "[大灾变] 更改未提交（%d）：%s", result, error);
    }
    if (Administrator(id, userid)) ShowCustomSettings(id, 0, index);
}

public PollCustomSave(task)
{
    new id = task - TASK_CUSTOM_SAVE;
    if (id < 1 || id > 32) return;
    new userid = g_PendingUserid[id];
    if (!userid || !Administrator(id, userid)) { ClearCustomPending(id); return; }
    new revision, count, busy, result, error[256];
    if (!CustomInfo(revision, count, busy, result, error, charsmax(error)))
    {
        ClearCustomPending(id);
        client_print(id, print_chat, "[大灾变] 保存状态不可用，请重新打开设置核实：%s", error);
        return;
    }
    if (busy && ++g_PendingPolls[id] <= 80)
    {
        set_task(0.25, "PollCustomSave", TASK_CUSTOM_SAVE + id);
        return;
    }
    new expectedRevision = g_PendingRevision[id], index = g_PendingSetting[id];
    new Float:expectedValue = g_PendingValue[id];
    ClearCustomPending(id);
    if (busy)
    {
        client_print(id, print_chat, "[大灾变] 后台仍在处理，尚不能确认永久保存；请稍后重新查看。");
        return;
    }
    new key[64], comment[512], type, nextMap, available, Float:value, Float:minimum, Float:maximum;
    if (result == CSOL_CUSTOM_SAVED && revision == expectedRevision + 1 && index >= 0 && index < count &&
        csol_custom_read(index, key, charsmax(key), comment, charsmax(comment), type, value, minimum, maximum, nextMap, available) &&
        (available || (type == CSOL_CUSTOM_BOOLEAN && expectedValue == 0.0)) &&
        value == expectedValue && Administrator(id, userid))
    {
        client_print(id, print_chat, "[大灾变] %s 已永久保存到JSON，修订 %d。%s", key, revision,
            nextMap ? "下次本图会话生效。" : "配套消费者将应用该值。");
    }
    else client_print(id, print_chat, "[大灾变] 未确认本次更改已保存，请刷新设置核实：%s", error);

    // The visible list may still contain the labels from before this save.
    new oldMenu, displayedMenu, page;
    if (g_ShowingSettings[id] && g_MenuRevision[id] == expectedRevision &&
        (g_BallotState < 0 || !get_xvar_num(g_BallotState)) &&
        player_menu_info(id, oldMenu, displayedMenu, page) && displayedMenu == g_Menu[id])
        ShowCustomSettings(id, page);
}

// All disabled rows carry a non-dispatchable command, even for a synthetic
// menu callback. A single cached callback supplies the client's grey key mask.
public EnchantDisabled(id, menu, item)
{
    return ITEM_DISABLED;
}

EnchantItem(menu, const text[], const key[], bool:enabled = true)
{
    if (enabled)
    {
        menu_additem(menu, text, key);
        return;
    }
    // newmenus.cpp skips MPROP_NUMBER_COLOR for disabled entries.
    // A numbered text slot has no key bit, but still counts for paging.
    // The only multi-page caller uses six previews and a return key.
    new line[192];
    formatex(line, charsmax(line), "      \d%d. %s\w", 1 + menu_items(menu) % (GALLERY_ROWS + 1), text);
    menu_addtext2(menu, line);
}

bool:EnchantUser(id, userid)
{
    return userid > 0 && ScenarioJoined(id) && get_user_userid(id) == userid &&
        (g_BallotState < 0 || get_xvar_num(g_BallotState) <= 0);
}

EnchantEntryItem(id, menu, const balance[])
{
    new data[CsolEnchantState];
    if (!csol_enchant_read(id, g_MenuUserid[id], 1, data) || !data[EEnabled]) return;
    new label[96];
    if (data[EPending]) copy(label, charsmax(label), "弹药附魔    正在结算");
    else if (!balance[0]) copy(label, charsmax(label), "弹药附魔    余额同步中");
    else formatex(label, charsmax(label), "弹药附魔    余额 %s 金币", balance);
    if (!data[EPending] && balance[0]) menu_additem(menu, label, "e");
    else
    {
        // The player menu uses its own numbering and indentation.
        if (g_EnchantDisabled < 0) g_EnchantDisabled = menu_makecallback("EnchantDisabled");
        menu_additem(menu, label, "-", 0, g_EnchantDisabled);
    }
}

// Keep the wallet's decimal string intact, including balances above INT_MAX.
bool:CanPay(const balance[], price)
{
    if (!balance[0] || balance[0] == '-' || price < 0) return false;
    new digits[12];
    num_to_str(price, digits, charsmax(digits));
    new size = strlen(balance);
    if (size != strlen(digits)) return size > strlen(digits);
    for (new i = 0; i < size; i++)
        if (balance[i] != digits[i]) return balance[i] > digits[i];
    return true;
}

EnchantSummary(const data[CsolEnchantState], output[], length)
{
    new name[48], branch[48];
    if (!data[EId] || !csol_enchant_label(data[EId], 0, name, charsmax(name)))
        copy(output, length, "尚未附魔");
    else if (data[EBranch] && csol_enchant_label(data[EId], data[EBranch], branch, charsmax(branch)))
        formatex(output, length, "%s  Lv.MAX  %s  XP 已满", name, branch);
    else if (data[EAwakening] && data[EXpNeed] > 0)
        formatex(output, length, "%s  %s  XP %d/%d  可免费觉醒", name, g_EnchantLevels[data[ELevel]], data[EXp], data[EXpNeed]);
    else if (data[EAwakening])
        formatex(output, length, "%s  %s  可免费觉醒", name, g_EnchantLevels[data[ELevel]]);
    else
        formatex(output, length, "%s  %s  XP %d/%d", name, g_EnchantLevels[data[ELevel]], data[EXp], data[EXpNeed]);
}

EnchantTitle(menu, hand, const subject[], const balance[], tickets)
{
    new title[160];
    if (balance[0])
        formatex(title, charsmax(title), "%s    %s    余额 %s 金币    晶核突破券 %d^n", g_EnchantHands[hand], subject, balance, tickets);
    else
        formatex(title, charsmax(title), "%s    %s    余额同步中    晶核突破券 %d^n", g_EnchantHands[hand], subject, tickets);
    menu_setprop(menu, MPROP_TITLE, title);
}

BuildEnchantHome(menu, hand, const data[CsolEnchantState], const balance[])
{
    new label[140], summary[100];
    EnchantTitle(menu, hand, "弹药附魔", balance, data[ETickets]);
    EnchantSummary(data, summary, charsmax(summary));
    formatex(label, charsmax(label), "切换槽位    %s", summary);
    menu_additem(menu, label, "switch");

    if (data[EOffer1]) menu_additem(menu, "继续三选一    已保留上次候选", "draw");
    else EnchantItem(menu, data[EId] ? "更换附魔" : "抽取附魔", "draw", data[EEnabledPacks] != 0);

    if (data[EAwakening]) copy(label, charsmax(label), "选择觉醒分支    免费");
    else if (data[ELevel] == 4) copy(label, charsmax(label), "已觉醒");
    else if (data[ELevel] == 3) formatex(label, charsmax(label), "觉醒    %d 金币", data[EUpgradePrice]);
    else if (data[EId]) formatex(label, charsmax(label), "升级至 %s    %d 金币", g_EnchantLevels[data[ELevel]+1], data[EUpgradePrice]);
    else copy(label, charsmax(label), "请先抽取附魔");
    EnchantItem(menu, label, "upgrade", data[EId] != 0 && (data[ELevel] < 4 || data[EAwakening] != 0));
    menu_additem(menu, "主武器槽详情", "main");
    menu_additem(menu, "副武器槽详情", "side");
    menu_additem(menu, "返回玩家菜单", "player");
    menu_additem(menu, "预览图鉴    26 种弹药", "gallery");
}

BuildEnchantDetails(menu, hand, const data[CsolEnchantState])
{
    new summary[100], title[390], label[48];
    EnchantSummary(data, summary, charsmax(summary));
    new enchant = data[EId], branch = data[EBranch];
    if (!enchant)
        formatex(title, charsmax(title), "%s    尚未附魔    同槽换枪可继承附魔和等级^n", g_EnchantHands[hand]);
    else
    {
        // A five-line title centers the money display on line three.
        formatex(title, charsmax(title), "%s    附魔详情    %s^n%s^n^n", g_EnchantHands[hand], summary,
            g_EnchantEffects[enchant]);
        if (branch) add(title, charsmax(title), branch == 1 ? g_EnchantA[enchant] : g_EnchantB[enchant]);
        add(title, charsmax(title), "^n附加伤害取决于附魔等级和目标血量");
    }
    menu_setprop(menu, MPROP_TITLE, title);
    formatex(label, charsmax(label), "查看%s", g_EnchantHands[3-hand]);
    menu_additem(menu, label, "other");
}

EnchantPayment(menu, bool:ticket)
{
    menu_additem(menu, ticket ? "改用战利品金币" : "改用 1 张晶核突破券", "payment");
}

BuildEnchantPacks(menu, hand, const data[CsolEnchantState], const balance[], bool:ticket)
{
    EnchantTitle(menu, hand, "选择定向包", balance, data[ETickets]);
    new label[112], key[4];
    for (new i = 0; i < 3; i++)
    {
        new price = data[CsolEnchantState:(_:EPrice1+i)];
        new bool:enabled = (data[EEnabledPacks] & (1 << i)) != 0;
        new bool:payable = ticket || CanPay(balance, price);
        if (!enabled) formatex(label, charsmax(label), "%s    暂未开放", g_EnchantPacks[i+1]);
        else if (ticket) formatex(label, charsmax(label), "%s    使用 1 张突破券", g_EnchantPacks[i+1]);
        else formatex(label, charsmax(label), "%s    %d 金币%s", g_EnchantPacks[i+1], price, payable ? "" : "（余额不足）");
        formatex(key, charsmax(key), "p%d", i+1);
        EnchantItem(menu, label, key, enabled && payable);
    }
    if (data[ETickets] > 0) EnchantPayment(menu, ticket);
}

BuildEnchantOffers(menu, hand, const data[CsolEnchantState], const balance[])
{
    new title[180], name[48], label[160], key[4];
    formatex(title, charsmax(title), "%s    %s    三选一    余额 %s 金币    已重随 %d 次^n^n关闭后保留本次候选",
        g_EnchantHands[hand], g_EnchantPacks[data[EPack]], balance[0] ? balance : "同步中", data[ERerolls]);
    menu_setprop(menu, MPROP_TITLE, title);
    for (new i = 0; i < 3; i++)
    {
        new enchant = data[CsolEnchantState:(_:EOffer1+i)];
        if (!csol_enchant_label(enchant, 0, name, charsmax(name))) continue;
        formatex(label, charsmax(label), "%s    %s", name, g_EnchantEffects[enchant]);
        formatex(key, charsmax(key), "s%d", i+1);
        menu_additem(menu, label, key);
    }
    new price = data[ERerollPrice];
    new bool:payable = price > 0 && CanPay(balance, price);
    if (price <= 0) copy(label, charsmax(label), "已列出本包所有附魔");
    else formatex(label, charsmax(label), "重随    %d 金币%s", price, payable ? "" : "（余额不足）");
    EnchantItem(menu, label, "reroll", payable);
}

BuildEnchantUpgrade(menu, hand, const data[CsolEnchantState], const balance[], bool:ticket)
{
    new summary[112], title[298], payment[72], label[168], branch[48];
    new price = data[EUpgradePrice], enchant = data[EId];
    new bool:payable = data[EAwakening] != 0 || ticket || CanPay(balance, price);
    if (data[EAwakening]) copy(payment, charsmax(payment), "免费觉醒");
    else if (ticket) copy(payment, charsmax(payment), "使用 1 张晶核突破券");
    else formatex(payment, charsmax(payment), "%d 金币%s", price, payable ? "" : "（余额不足）");
    EnchantSummary(data, summary, charsmax(summary));
    if (data[ELevel] >= 3)
    {
        formatex(title, charsmax(title), "%s    选择觉醒分支    %s^n^n%s", g_EnchantHands[hand], summary, payment);
        for (new i = 1; i <= 2; i++)
        {
            if (!csol_enchant_label(enchant, i, branch, charsmax(branch))) continue;
            formatex(label, charsmax(label), "%s  %s    %s", i == 1 ? "A" : "B", branch,
                i == 1 ? g_EnchantA[enchant] : g_EnchantB[enchant]);
            EnchantItem(menu, label, i == 1 ? "A" : "B", payable);
        }
    }
    else
    {
        formatex(title, charsmax(title), "%s    槽位升级    %s^n^n按当前经验计价    余额 %s 金币", g_EnchantHands[hand], summary,
            balance[0] ? balance : "同步中");
        formatex(label, charsmax(label), "升至 %s    %s", g_EnchantLevels[data[ELevel]+1], payment);
        EnchantItem(menu, label, "level", payable);
    }
    menu_setprop(menu, MPROP_TITLE, title);
    if (!data[EAwakening] && data[ETickets] > 0) EnchantPayment(menu, ticket);
}

BuildEnchantAdmin(menu, hand, const data[CsolEnchantState])
{
    new label[96];
    menu_setprop(menu, MPROP_TITLE, data[EPending] ? "附魔管理    正在处理" :
        (data[EConfigured] ? "附魔管理    开关永久保存" : "附魔管理    设置暂不可用"));
    new bool:editable = data[EConfigured] && !data[EPending];
    EnchantItem(menu, data[EEnabled] ? "弹药附魔    已开启" : "弹药附魔    已关闭", "enable", editable);
    EnchantItem(menu, data[EGlint] ? "武器流光    已开启" : "武器流光    已关闭", "glint", editable);
    formatex(label, charsmax(label), "切换测试槽位    %s", g_EnchantHands[hand]);
    menu_additem(menu, label, "adminswitch");
    new bool:canTest = data[EEnabled] && !data[EPending];
    EnchantItem(menu, "测试    赋予指定附魔", "give", canTest);
    EnchantItem(menu, "测试    当前槽位升阶", "promote", canTest && data[EId] && data[ELevel] < 4);
    EnchantItem(menu, "测试    脚下生成觉醒晶核", "core", canTest);
    menu_additem(menu, "测试命令说明", "help");
    menu_additem(menu, "返回管理员菜单", "adminback");
}

BuildEnchantGive(menu, hand)
{
    new label[100], name[48], key[6];
    formatex(label, charsmax(label), "%s    赋予 Lv.1 测试附魔", g_EnchantHands[hand]);
    menu_setprop(menu, MPROP_TITLE, label);
    for (new i = 1; i < sizeof g_EnchantEffects; i++)
    {
        if (!csol_enchant_label(i, 0, name, charsmax(name))) continue;
        formatex(label, charsmax(label), "%s    编号 %d", name, i);
        formatex(key, charsmax(key), "g%d", i);
        menu_additem(menu, label, key);
    }
    menu_additem(menu, "返回附魔管理", "manage");
    menu_setprop(menu, MPROP_NEXTNAME, "下一页");
    menu_setprop(menu, MPROP_BACKNAME, "上一页");
}

bool:EnchantRead(id, userid, hand, data[CsolEnchantState])
{
    if (!csol_enchant_read(id, userid, hand, data) ||
        !(0 <= data[EId] < sizeof g_EnchantEffects) || !(0 <= data[ELevel] < sizeof g_EnchantLevels) ||
        !(0 <= data[EBranch] <= 2) || !(0 <= data[EPack] < sizeof g_EnchantPacks)) return false;
    if (data[EOffer1])
    {
        if (!data[EPack]) return false;
        for (new i = 0; i < 3; i++)
            if (!(1 <= data[CsolEnchantState:(_:EOffer1+i)] < sizeof g_EnchantEffects)) return false;
    }
    return true;
}

EnchantChoicePage(id, hand, const data[CsolEnchantState])
{
    if (data[EAwakening] && (!data[EOffer1] || g_EnchantChoice[id][hand-1] != EnchantOffers))
        return EnchantBranches;
    return data[EOffer1] ? EnchantOffers : EnchantHome;
}

bool:EnchantAdminVisible(id, menu)
{
    new legacy, current, page;
    return player_menu_info(id, legacy, current, page) && current == menu && !page;
}

// Save success and failure both clear EPending. Only MP knows the receipt;
// a failed write can retain the previous revision and both switch values.
public PollEnchantSave(const owner[EnchantWatch], task)
{
    new id = task - TASK_ENCHANT_SAVE;
    if (id < 1 || id > 32 || g_Menu[id] != owner[WatchMenu] || g_MenuUserid[id] != owner[WatchUserid] ||
        g_EnchantPage[id] != EnchantAdmin || g_EnchantHand[id] != owner[WatchHand] || !g_EnchantData[id][EPending]) return;
    if (!EnchantUser(id, owner[WatchUserid]) || !Administrator(id, owner[WatchUserid]) ||
        !EnchantAdminVisible(id, owner[WatchMenu]))
    {
        remove_task(task);
        return;
    }
    ShowEnchant(id, owner[WatchHand], EnchantAdmin, false, owner[WatchMenu]);
}

BuildEnchantGallery(menu)
{
    menu_setprop(menu, MPROP_TITLE, "预览图鉴    免费试播");
    new name[48], label[72];
    // Keep the same six IDs and a return key on every AMXX page.
    for (new i = 1; i < sizeof g_EnchantEffects; i++)
    {
        if (csol_enchant_label(i, 0, name, charsmax(name)))
        {
            formatex(label, charsmax(label), "%02d    %s", i, name);
            menu_additem(menu, label, "preview");
        }
        else EnchantItem(menu, "暂不可用", "-", false);
        if (!(i % GALLERY_ROWS) || i == sizeof g_EnchantEffects - 1)
            menu_additem(menu, "返回弹药附魔", "home");
    }
    menu_setprop(menu, MPROP_NEXTNAME, "下一页");
    menu_setprop(menu, MPROP_BACKNAME, "上一页");
}

BeginEnchantPage(id, userid, hand, page, const data[CsolEnchantState], bool:ticket = false)
{
    // A fixed registration title avoids allocating new menu IDs for prices,
    // levels and candidates. Snapshot only this handle's displayed quotation.
    new menu = menu_create("大灾变^n弹药附魔", "EnchantMenuHandler");
    g_Menu[id] = menu;
    g_MenuUserid[id] = userid;
    g_EnchantHand[id] = hand;
    g_EnchantData[id] = data;
    g_EnchantPage[id] = page;
    g_EnchantTicket[id] = ticket;
    return menu;
}

EnchantKeys(menu, page)
{
    // A single seven-row AMXX page reserves keys 8/9 and puts Exit on 0.
    // All eight admin actions stay on one page. With pagination disabled,
    // MEXIT_FORCE follows the final item, so reserve key 9 as a blank.
    // Reserve title space for account money and inset keys past the buy icon.
    menu_setprop(menu, MPROP_NUMBER_COLOR, "      \r");
    menu_setprop(menu, MPROP_PERPAGE, page == EnchantAdmin ? 0 : 7);
    if (page == EnchantAdmin) menu_addblank2(menu);
    menu_setprop(menu, MPROP_EXIT, MEXIT_FORCE);
    menu_setprop(menu, MPROP_EXITNAME, "关闭");
}

ShowEnchant(id, hand, page, bool:ticket = false, refreshMenu = -1, galleryPage = 0)
{
    if (!ScenarioJoined(id)) return;
    new userid = get_user_userid(id), data[CsolEnchantState];
    if (!EnchantUser(id, userid)) return;
    if (hand != 1 && hand != 2) hand = 1;
    if (!EnchantRead(id, userid, hand, data)) return;
    new bool:admin = page == EnchantAdmin || page == EnchantGive;
    if (admin && !Administrator(id, userid)) return;
    if (refreshMenu != -1 && (data[EPending] || g_Menu[id] != refreshMenu || g_MenuUserid[id] != userid ||
        g_EnchantPage[id] != EnchantAdmin || g_EnchantHand[id] != hand || !EnchantAdminVisible(id, refreshMenu))) return;
    if ((!data[EEnabled] || data[EPending]) && page != EnchantAdmin)
    {
        if (data[EPending]) client_print(id, print_chat, "[附魔] 正在处理，请稍候。");
        return;
    }

    if (page == EnchantEntry)
    {
        // Restore the retained choice after Escape, death or a chapter change.
        if (!data[EAwakening] && !data[EOffer1])
        {
            new other[CsolEnchantState];
            if (EnchantRead(id, userid, 3-hand, other) && (other[EAwakening] || other[EOffer1]))
            {
                data = other;
                hand = 3-hand;
            }
        }
        page = EnchantChoicePage(id, hand, data);
    }
    if (page == EnchantPacks && data[EOffer1]) page = EnchantOffers;
    if (page == EnchantOffers && !data[EOffer1]) page = EnchantHome;
    if (page == EnchantUpgrade || page == EnchantBranches)
    {
        if (!data[EId] || (data[ELevel] == 4 && !data[EAwakening])) page = EnchantHome;
        else page = data[ELevel] >= 3 ? EnchantBranches : EnchantUpgrade;
    }
    if (data[EAwakening] && page == EnchantBranches) ticket = false;
    if (data[ETickets] < 1) ticket = false;

    new balance[24];
    new bool:operating = !admin && page != EnchantDetails && page != EnchantGallery;
    if (operating) csol_scenario_coin_balance(id, balance, charsmax(balance));
    if (!EnchantUser(id, userid)) return;
    CloseFinishMenu(id);
    if (!EnchantUser(id, userid) || g_Menu[id] != -1 || (admin && !Administrator(id, userid))) return;
    if (refreshMenu != -1)
    {
        new legacy, current, oldPage;
        if (player_menu_info(id, legacy, current, oldPage)) return;
    }

    new menu = BeginEnchantPage(id, userid, hand, page, data, ticket);
    if (operating) g_EnchantSelected[id] = hand;
    // Only remember which choice to resume while both actually exist.
    // A subsequent new core should still bring up its free branches first.
    if (!data[EAwakening] || !data[EOffer1]) g_EnchantChoice[id][hand-1] = EnchantNone;
    else if (page == EnchantOffers || page == EnchantBranches) g_EnchantChoice[id][hand-1] = page;

    switch (page)
    {
        case EnchantHome: BuildEnchantHome(menu, hand, data, balance);
        case EnchantPacks: BuildEnchantPacks(menu, hand, data, balance, ticket);
        case EnchantOffers: BuildEnchantOffers(menu, hand, data, balance);
        case EnchantUpgrade, EnchantBranches: BuildEnchantUpgrade(menu, hand, data, balance, ticket);
        case EnchantDetails: BuildEnchantDetails(menu, hand, data);
        case EnchantAdmin: BuildEnchantAdmin(menu, hand, data);
        case EnchantGive: BuildEnchantGive(menu, hand);
        case EnchantGallery: BuildEnchantGallery(menu);
    }
    if (!admin && page != EnchantHome && page != EnchantGallery)
        menu_additem(menu, "返回弹药附魔", "home");
    // Append these after Back to preserve the selection and reroll keys.
    if (page == EnchantOffers) menu_additem(menu, "预览本次候选", "preview");
    if (page == EnchantDetails && data[EId]) menu_additem(menu, "预览此弹药", "preview");
    EnchantKeys(menu, page);
    if (page == EnchantAdmin && data[EPending])
    {
        // One task for this visible snapshot. Close, back, slot switch and
        // disconnect all retire it before destroying the old menu.
        new owner[EnchantWatch];
        owner[WatchUserid] = userid;
        owner[WatchMenu] = menu;
        owner[WatchHand] = hand;
        set_task(0.25, "PollEnchantSave", TASK_ENCHANT_SAVE + id, owner, sizeof owner, "b");
    }
    menu_display(id, menu, page == EnchantGallery ? galleryPage : 0);
}

// Only an explicit playback or step sends an action. Opening the card must
// stay silent so visual-only playback never starts with an unwanted sound.
ShowEnchantPreview(id, userid, hand, const data[CsolEnchantState], from, index, mode = 0)
{
    new bool:offers = from == EnchantOffers;
    new count = offers ? 3 : sizeof g_EnchantEffects - 1;
    if (!(1 <= index <= count) || !(0 <= mode <= 3)) return;
    new enchant = index;
    if (offers) enchant = data[CsolEnchantState:(_:EOffer1+index-1)];
    if (!(1 <= enchant < sizeof g_EnchantEffects)) return;
    new name[48], title[164], label[48], legacy, current, oldPage;
    if (!csol_enchant_label(enchant, 0, name, charsmax(name)) || !EnchantUser(id, userid) ||
        g_Menu[id] != -1 || player_menu_info(id, legacy, current, oldPage)) return;
    new bool:retry = false;
    if (mode)
    {
        retry = !csol_enchant_action(id, userid, hand, data[ERevision], ENCHANT_PREVIEW,
            enchant + 32 * mode, 0, false);
        if (!EnchantUser(id, userid) || g_Menu[id] != -1 || player_menu_info(id, legacy, current, oldPage)) return;
        if (retry)
        {
            new fresh[CsolEnchantState];
            if (!EnchantRead(id, userid, hand, fresh) || !fresh[EEnabled] || fresh[EPending] ||
                !EnchantUser(id, userid) || g_Menu[id] != -1) return;
            // Never retry a different quote automatically or replace an offer.
            if (fresh[ERevision] != data[ERevision])
            {
                ShowEnchant(id, hand, from, false, -1, (index-1) / GALLERY_ROWS);
                return;
            }
        }
    }
    else mode = 3;

    new menu = BeginEnchantPage(id, userid, hand, EnchantPreview, data);
    g_PreviewFrom[id] = from;
    g_PreviewIndex[id] = index;
    g_PreviewMode[id] = mode;
    // Keep the left-side controls short, leaving the center of the view clear.
    formatex(title, charsmax(title), "%s  %d/%d    %s    %s^n%s", offers ? "候选" : "预览",
        index, count, name, g_EnchantEffects[enchant], retry ? "^n暂未播放，请稍后重试" : "");
    menu_setprop(menu, MPROP_TITLE, title);
    menu_additem(menu, "只看特效", "visual");
    menu_additem(menu, "只听音效", "sound");
    menu_additem(menu, "特效与音效合播", "both");
    formatex(label, charsmax(label), "上一种    %s", g_PreviewModes[mode]);
    menu_additem(menu, label, "prev");
    formatex(label, charsmax(label), "下一种    %s", g_PreviewModes[mode]);
    menu_additem(menu, label, "next");
    menu_additem(menu, offers ? "返回三选一" : (from == EnchantDetails ? "返回详情" : "返回图鉴"), "back");
    EnchantKeys(menu, EnchantPreview);
    menu_display(id, menu);
}

public csol_enchant_popup(id, userid, hand)
{
    if (!EnchantUser(id, userid) || (hand != 1 && hand != 2)) return;
    if (!g_EnchantPopupUserid[id]) RequestFrame("OpenEnchantPopup", id);
    g_EnchantPopupUserid[id] = userid;
    g_EnchantPopupHand[id] = hand;
}

public OpenEnchantPopup(id)
{
    if (id < 1 || id > 32) return;
    new userid = g_EnchantPopupUserid[id], hand = g_EnchantPopupHand[id];
    g_EnchantPopupUserid[id] = 0;
    if (!EnchantUser(id, userid)) return;
    new data[CsolEnchantState];
    if (!EnchantRead(id, userid, hand, data) || !data[EEnabled] || data[EPending] ||
        (!data[EAwakening] && !data[EOffer1])) return;
    new page = EnchantChoicePage(id, hand, data);
    new oldMenu, current, oldPage;
    if (player_menu_info(id, oldMenu, current, oldPage))
    {
        if (current != g_Menu[id] || !g_EnchantPage[id] || g_EnchantPage[id] == EnchantAdmin || g_EnchantPage[id] == EnchantGive)
        {
            client_print(id, print_chat, "[附魔] 已保留进度，按 M 打开弹药附魔。");
            return;
        }
        // A synchronous grant may already have displayed the exact choice.
        if (g_MenuUserid[id] == userid && g_EnchantHand[id] == hand &&
            (g_EnchantPage[id] == page || (g_EnchantPage[id] == EnchantPreview && g_PreviewFrom[id] == page)) &&
            g_EnchantData[id][ERevision] == data[ERevision] && g_EnchantData[id][EAwakening] == data[EAwakening] &&
            g_EnchantData[id][EId] == data[EId] && g_EnchantData[id][EOffer1] == data[EOffer1] &&
            g_EnchantData[id][EOffer2] == data[EOffer2] && g_EnchantData[id][EOffer3] == data[EOffer3]) return;
    }
    ShowEnchant(id, hand, page);
}

EnchantDebugHelp(id)
{
    console_print(id, "amx_enchant_give <槽位> <附魔编号> [等级] [觉醒分支]");
    console_print(id, "槽位 1 主  2 副，等级 1 至 4。仅 4 级须指定分支 1 或 2。");
    console_print(id, "amx_enchant_level <槽位>  升阶");
    console_print(id, "amx_enchant_core  在脚下生成测试晶核");
    new label[48];
    for (new i = 1; i < sizeof g_EnchantEffects; i++)
        if (csol_enchant_label(i, 0, label, charsmax(label))) console_print(id, "%d  %s", i, label);
    client_print(id, print_chat, "[附魔] 控制台已列出测试命令与附魔编号。");
}

EnchantDebugNumber(arg, maximum)
{
    new text[8];
    read_argv(arg, text, charsmax(text));
    new length = strlen(text);
    if (length < 1 || length > 2 || text[0] == '0') return -1;
    for (new i = 0; i < length; i++)
        if (text[i] < '0' || text[i] > '9') return -1;
    new value = str_to_num(text);
    return value <= maximum ? value : -1;
}

RunEnchantDebug(id, userid, hand, enchant, level, branch)
{
    if (!Administrator(id, userid)) return;
    if (csol_enchant_debug(id, userid, hand, enchant, level, branch))
        log_amx("附魔测试 userid=%d hand=%d id=%d level=%d branch=%d", userid, hand, enchant, level, branch);
    else if (Administrator(id, userid))
        client_print(id, print_chat, "[附魔] 操作未执行，请检查存活状态、附魔开关和槽位。");
}

public CommandEnchantDebug(id)
{
    if (!Administrator(id)) return PLUGIN_HANDLED;
    new userid = get_user_userid(id), command[32], argc = read_argc();
    read_argv(0, command, charsmax(command));
    if (equal(command, "amx_enchant_core") && argc == 1)
        RunEnchantDebug(id, userid, 0, 0, 0, 0);
    else if (equal(command, "amx_enchant_level") && argc == 2)
    {
        new hand = EnchantDebugNumber(1, 2);
        if (hand > 0) RunEnchantDebug(id, userid, hand, 0, 0, 0);
        else EnchantDebugHelp(id);
    }
    else if (equal(command, "amx_enchant_give") && 3 <= argc <= 5)
    {
        new hand = EnchantDebugNumber(1, 2), enchant = EnchantDebugNumber(2, sizeof g_EnchantEffects-1);
        new level = argc >= 4 ? EnchantDebugNumber(3, 4) : 1;
        new branch = argc == 5 ? EnchantDebugNumber(4, 2) : 0;
        if (hand > 0 && enchant > 0 && level > 0 && (level == 4 ? branch > 0 : branch == 0))
            RunEnchantDebug(id, userid, hand, enchant, level, branch);
        else EnchantDebugHelp(id);
    }
    else EnchantDebugHelp(id);
    return PLUGIN_HANDLED;
}

SubmitEnchant(id, userid, hand, revision, action, value, price, bool:ticket)
{
    if (!EnchantUser(id, userid)) return;
    new bool:admin = action == ENCHANT_ENABLE || action == ENCHANT_GLINT;
    if (admin && !Administrator(id, userid)) return;
    new bool:accepted = csol_enchant_action(id, userid, hand, revision, action, value, price, ticket);
    if (!EnchantUser(id, userid) || g_Menu[id] != -1) return;
    if (admin)
    {
        if (!Administrator(id, userid)) return;
        if (accepted) log_amx("附魔设置请求 userid=%d action=%d value=%d", userid, action, value);
        else client_print(id, print_chat, "[附魔] 设置已变化或正在保存，请重试。");
        ShowEnchant(id, hand, EnchantAdmin);
        return;
    }
    if (accepted && (action == ENCHANT_ROLL || action == ENCHANT_REROLL) && g_EnchantData[id][EAwakening])
        g_EnchantChoice[id][hand-1] = EnchantOffers;
    new data[CsolEnchantState];
    if (!EnchantRead(id, userid, hand, data) || !data[EEnabled] || data[EPending]) return;
    // A delayed debit reopens from the authoritative grant event.
    ShowEnchant(id, hand, EnchantChoicePage(id, hand, data));
}

public EnchantMenuHandler(id, menu, item)
{
    if (id < 1 || id > 32 || g_Menu[id] != menu || !g_EnchantPage[id]) return PLUGIN_HANDLED;
    new userid = g_MenuUserid[id], hand = g_EnchantHand[id], page = g_EnchantPage[id];
    new data[CsolEnchantState], key[20], bool:ticket = g_EnchantTicket[id];
    data = g_EnchantData[id];
    new bool:hasItem = item >= 0 && menu_item_getinfo(menu, item, _, key, charsmax(key));
    g_Menu[id] = -1;
    RetireEnchantPage(id);
    menu_destroy(menu);
    if (!hasItem || !key[0] || key[0] == '-' || g_Menu[id] != -1 || !EnchantUser(id, userid))
        return PLUGIN_HANDLED;

    if (page == EnchantAdmin || page == EnchantGive)
    {
        if (!Administrator(id, userid)) return PLUGIN_HANDLED;
        if (equal(key, "enable") || equal(key, "glint"))
        {
            new bool:system = equal(key, "enable") != 0;
            SubmitEnchant(id, userid, hand, data[ERevision], system ? ENCHANT_ENABLE : ENCHANT_GLINT,
                system ? !data[EEnabled] : !data[EGlint], 0, false);
        }
        else if (equal(key, "adminswitch")) ShowEnchant(id, 3-hand, EnchantAdmin);
        else if (equal(key, "manage")) ShowEnchant(id, hand, EnchantAdmin);
        else if (equal(key, "adminback")) ShowFinishMenu(id);
        else if (equal(key, "help")) EnchantDebugHelp(id);
        else if (equal(key, "give")) ShowEnchant(id, hand, EnchantGive);
        else if (equal(key, "promote")) RunEnchantDebug(id, userid, hand, 0, 0, 0);
        else if (equal(key, "core")) RunEnchantDebug(id, userid, 0, 0, 0, 0);
        else if (page == EnchantGive && key[0] == 'g') RunEnchantDebug(id, userid, hand, str_to_num(key[1]), 1, 0);
        return PLUGIN_HANDLED;
    }

    if (page == EnchantPreview)
    {
        new from = g_PreviewFrom[id], index = g_PreviewIndex[id], mode = g_PreviewMode[id];
        new count = from == EnchantOffers ? 3 : sizeof g_EnchantEffects - 1;
        if (equal(key, "back"))
        {
            ShowEnchant(id, hand, from, false, -1, (index-1) / GALLERY_ROWS);
            return PLUGIN_HANDLED;
        }
        if (equal(key, "visual")) mode = 1;
        else if (equal(key, "sound")) mode = 2;
        else if (equal(key, "both")) mode = 3;
        else if (equal(key, "prev")) index = index == 1 ? count : index - 1;
        else if (equal(key, "next")) index = index == count ? 1 : index + 1;
        else return PLUGIN_HANDLED;
        ShowEnchantPreview(id, userid, hand, data, from, index, mode);
        return PLUGIN_HANDLED;
    }

    if (page == EnchantHome && equal(key, "gallery")) ShowEnchant(id, hand, EnchantGallery);
    else if (equal(key, "preview"))
    {
        if (page == EnchantGallery)
            ShowEnchantPreview(id, userid, hand, data, page, item - item / (GALLERY_ROWS+1) + 1);
        else if (page == EnchantOffers) ShowEnchantPreview(id, userid, hand, data, page, 1);
        else if (page == EnchantDetails) ShowEnchantPreview(id, userid, hand, data, page, data[EId]);
    }
    else if (equal(key, "player")) ShowPlayerMenu(id);
    else if (equal(key, "home")) ShowEnchant(id, g_EnchantSelected[id], EnchantHome);
    else if (equal(key, "switch")) ShowEnchant(id, 3-hand, EnchantHome);
    else if (equal(key, "draw")) ShowEnchant(id, hand, EnchantPacks);
    else if (equal(key, "upgrade")) ShowEnchant(id, hand, EnchantUpgrade);
    else if (equal(key, "main")) ShowEnchant(id, 1, EnchantDetails);
    else if (equal(key, "side")) ShowEnchant(id, 2, EnchantDetails);
    else if (equal(key, "other")) ShowEnchant(id, 3-hand, EnchantDetails);
    else if (equal(key, "payment")) ShowEnchant(id, hand, page, !ticket);
    else if (page == EnchantPacks && key[0] == 'p' && '1' <= key[1] <= '3')
    {
        new pack = key[1] - '0';
        SubmitEnchant(id, userid, hand, data[ERevision], ENCHANT_ROLL, pack,
            ticket ? 0 : data[CsolEnchantState:(_:EPrice1+pack-1)], ticket);
    }
    else if (page == EnchantOffers && key[0] == 's' && '1' <= key[1] <= '3')
    {
        new index = key[1] - '1';
        SubmitEnchant(id, userid, hand, data[ERevision], ENCHANT_SELECT,
            data[CsolEnchantState:(_:EOffer1+index)], 0, false);
    }
    else if (page == EnchantOffers && equal(key, "reroll"))
        SubmitEnchant(id, userid, hand, data[ERevision], ENCHANT_REROLL, 0, data[ERerollPrice], false);
    else if (page == EnchantUpgrade && equal(key, "level"))
        SubmitEnchant(id, userid, hand, data[ERevision], ENCHANT_UPGRADE, 0, ticket ? 0 : data[EUpgradePrice], ticket);
    else if (page == EnchantBranches && (equal(key, "A") || equal(key, "B")))
        SubmitEnchant(id, userid, hand, data[ERevision], ENCHANT_AWAKEN, key[0] == 'A' ? 1 : 2,
            (ticket || data[EAwakening]) ? 0 : data[EUpgradePrice], ticket);
    return PLUGIN_HANDLED;
}
