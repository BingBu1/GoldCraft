// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/server/custom/ammo_enchant_config.hpp"
#include "../../native/csol/server/custom/settings_store.hpp"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>

using namespace csol::scenario::enchant;
namespace custom = csol::scenario::custom;
namespace fs = std::filesystem;

static std::atomic<unsigned> allocations{};
void* operator new(std::size_t size)
{
    ++allocations;
    if (void* result = std::malloc(size ? size : 1)) return result;
    throw std::bad_alloc{};
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace
{
unsigned checks{}, fields{};
void Check(bool pass, const char* message)
{
    ++checks;
    if (!pass) throw std::runtime_error(message);
}
std::string Read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    Check(bool(file), "fixture file readable");
    return {std::istreambuf_iterator<char>{file}, {}};
}
void Write(const fs::path& path, std::string_view text)
{
    std::ofstream file(path, std::ios::binary);
    file << text;
    Check(bool(file), "fixture file written");
}
fs::path Target(const fs::path& game) { return game / "addons/goldcraft/config/ammo_enchant.json"; }
SaveResult Wait(std::string& error)
{
    const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < timeout)
    {
        const auto result = PollConfig(error);
        if (result != SaveResult::Idle) return result;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    throw std::runtime_error("timed out waiting for writer");
}

void Invalid(std::string_view json)
{
    Config output;
    output.reroll = 177;
    const Config before = output;
    std::string error;
    if (ParseConfig(json, output, error) || output != before || error.empty())
        throw std::runtime_error("accepted invalid document or mutated output: " + std::string(json.substr(0, 300)));
    ++checks;
}
constexpr const char* oldAcid = R"({"parameters":{
    "lv1_exposure":0.04,"lv2_exposure":0.06,"lv3_exposure":0.08,
    "lv1_armor_loss":0,"lv2_armor_loss":0,"lv3_armor_loss":0.3,
    "lv1_duration":6,"lv2_duration":8,"lv3_duration":8,"stacks":5,
    "a_fraction":0.015,"a_cap":500,"b_radius":160,"b_transfer":0.5}})";
constexpr const char* oldBomb = R"({"enabled":false,"parameters":{
    "lv1_chance":0.14,"lv2_chance":0.18,"lv3_chance":0.22,
    "lv1_icd":1.8,"lv2_icd":1.45,"lv3_icd":1.1}})";

void AcidAndBomb()
{
    Config loaded;
    const Config defaults;
    std::string error;
    const auto& acid = loaded.effects.acid;
    const auto& bomb = loaded.effects.bomb;
    const std::string head = R"({"version":1,"enchants":{"corrosive_acid":)";
    const std::string pair = head + oldAcid + R"(,"living_bomb":)";
    const auto prior = pair + oldBomb + "}}";
    Check(ParseConfig(prior, loaded, error) && !loaded.entries[24].enabled &&
          loaded.effects == defaults.effects, "old factory tuning upgrades, disabled bomb stays disabled");
    Check(acid.dot == fx::Levels{.08f,.10f,.12f} && acid.burst == fx::Levels{.70f,.75f,.80f} &&
          acid.stacks == 5 && acid.radius == 160 && bomb.chance == fx::Levels{.50f,.65f,.80f} &&
          bomb.icd == fx::Levels{.50f,.35f,.20f}, "DOT, blast and bomb factory tuning");
    const auto current = SerializeConfig(loaded);
    Check(current.find("lv3_armor_loss") == std::string::npos &&
          current.find("lv1_dot") != std::string::npos, "new templates omit retired fields");
    auto custom = prior;
    custom.replace(custom.find("1.45"), 4, "0.41");
    Check(ParseConfig(custom, loaded, error) && bomb.icd == fx::Levels{1.8f,.41f,1.1f} &&
          bomb.chance == fx::Levels{.14f,.18f,.22f}, "one custom cooldown preserves both triples");
    custom = prior;
    custom.replace(custom.find("0.22"), 4, "0.30");
    Check(ParseConfig(custom, loaded, error) && bomb.chance.third == .30f && bomb.icd.second == 1.45f,
          "one custom probability preserves both triples");
    Check(ParseConfig(pair + R"({"parameters":{"lv1_chance":0.14,"lv2_icd":1.45}}}})", loaded, error) &&
          bomb.chance == fx::Levels{.14f,.65f,.80f} && bomb.icd == fx::Levels{.5f,1.45f,.2f},
          "sparse old values remain explicit");
    Check(ParseConfig(head + R"({"parameters":{"lv1_dot":0.1,"lv1_exposure":0.3,"radius":105,
          "lv2_burst":1.1,"stacks":4}},"living_bomb":)" + oldBomb + "}}", loaded, error) &&
          acid.dot.first == .1f && acid.radius == 105 && acid.stacks == 4 && acid.burst.second == 1.1f &&
          bomb.chance.first == .14f && bomb.icd.first == 1.8f, "explicit tuning with legacy keys");
    Check(ParseConfig(SerializeConfig(loaded), loaded, error) && bomb.chance.first == .14f &&
          bomb.icd.first == 1.8f, "current template may intentionally request the old rates");
    Invalid(head + R"({"parameters":{"lv1_exposure":0.51}}}})");
    Invalid(head + R"({"parameters":{"lv2_armor_loss":true}}}})");
    Invalid(head + R"({"parameters":{"lv2_armor_loss":0,"lv2_armor_loss":0.1}}}})");
    Invalid(head + R"({"parameters":{"lv4_exposure":0.1}}}})");
    Invalid(head + R"({"parameters":{"lv2_burst":0.5,"lv2_burst":0.1}}}})");
}

void Grammar()
{
    Config loaded;
    const Config defaults;
    std::string error;
    const auto encoded = SerializeConfig(defaults);
    Check(encoded.size() < custom::MaximumBytes, "template is bounded");
    Check(ParseConfig(encoded, loaded, error) && loaded == defaults, "default full template round trip");
    Check(loaded.enabled && loaded.glint && loaded.inherit, "enabled by default");
    Check(loaded.xp == std::array{60, 120, 240} && loaded.upgrade == std::array{70, 140, 280} &&
          loaded.prices == std::array{40, 40, 50} && loaded.reroll == 18 && loaded.discount == .75f,
          "default economy");
    Check(loaded.perSecond == 8 && loaded.perFrame == 16 && loaded.lights == 4 &&
          loaded.gravityLimit == 8 && loaded.poolLimit == 16 && loaded.coreLimit == 6 &&
          loaded.coreSeconds == 45 && loaded.vulnerabilityCap == 2, "default hard limits");
    Check(ParseConfig(R"({"version":1})", loaded, error) && loaded == defaults, "partial root keeps defaults");

    const auto& p=loaded.effects.power;
    Check(p.first==.36f && p.second==.64f && p.third==.96f && p.awakened==1.5f &&
          p.impact==.1f && p.support==.14f && p.focused==.18f &&
          p.elite==.2f && p.special==.05f && p.boss==.0035f && p.wall==.02f, "standalone damage defaults");
    Check(ParseConfig(R"({"version":1,"classes":{"mg":{"power_mult":0.75}}})",loaded,error) &&
          loaded.effects.power==defaults.effects.power && loaded.classes[4].powerMult==.75f,
          "pre-damage config inherits tiers and retains gun category settings");
    Check(ParseConfig(R"({"version":1,"damage":{"lv1":0.5,"max":2,"boss":0.005}})",loaded,error) &&
          p.first==.5f && p.awakened==2 && p.boss==.005f && p.second==defaults.effects.power.second,
          "sparse damage tuning");
    Invalid(R"({"version":1,"damage":{"lv1":0.7}})");
    Invalid(R"({"version":1,"damage":{"max":0.6}})");
    Invalid(R"({"version":1,"damage":{"boss":0}})");
    Invalid(R"({"version":1,"damage":{"wall":0.2}})");
    Invalid(R"({"version":1,"damage":{"impact":0.2,"impact":0.5}})");
    Invalid(R"({"version":1,"damage":{"missing":0.7}})");
    Check(ParseConfig(encoded, loaded, error) && loaded==defaults,"reset default tiers");
    std::array<int, 4> counts{};
    for (int id = 1; id <= Count; ++id)
    {
        Check(loaded.entries[id] == Entry{true, Pack(id), DefaultStyle(id)}, "catalog parity");
        ++counts[loaded.entries[id].pack];
        Packet packet, copy;
        packet.kind = Kind::Style;
        packet.id = id;
        packet.style = loaded.entries[id].style;
        Check(Decode(Encode(packet).Data(), copy) && copy.style == packet.style,
              "default styles accepted by actual protocol");
        unsigned branchA{}, branchB{}, levels{};
        Check(fx::Visit(loaded.effects, id, [&](const fx::Field& field, float& member) {
            ++fields;
            std::string_view key = field.key;
            branchA += key.starts_with("a_");
            branchB += key.starts_with("b_");
            levels += key.starts_with("lv");
            Check(field.initial == member && member >= field.minimum && member <= field.maximum,
                  "effect defaults and bounds");
            const std::string head = std::string("{\"version\":1,\"enchants\":{\"") + Key(id) +
                "\":{\"parameters\":{\"" + field.key + "\":";
            Invalid(head + "false}}}}");
            Invalid(head + std::to_string(field.minimum - 1) + "}}}}");
            Invalid(head + std::to_string(field.maximum + 1) + "}}}}");
            if (field.integer) Invalid(head + std::to_string(field.minimum + .25f) + "}}}}");
            // Exercise every key with a non-default value, using a nearby
            // valid side to avoid crossing a dependent parameter boundary.
            const float initial = member;
            member = field.minimum;
            if (member == initial || !fx::Valid(loaded.effects)) member = field.maximum;
            if (!fx::Valid(loaded.effects)) member = initial + 1; // Middle beam width has two neighbours.
            Check(member != initial && fx::Valid(loaded.effects), "distinct legal test value exists");
            Config parsed;
            const auto changed = SerializeConfig(loaded);
            Check(ParseConfig(changed, parsed, error) && parsed == loaded, "full typed effect round trip");
            member = initial;
            return true;
        }), "registered effect ID");
        Check(branchA && branchB && levels >= 3, "level and both awakening parameter groups present");
    }
    Check(counts == std::array{0, 11, 12, 3}, "three complete distinct packs");
    Check(loaded == defaults, "effect validation restores every field");
    const char* sample = R"({
        "version": 1,
        "enabled": false, "glint": false, "inherit": false,
        "economy": {"pack_prices": [1, 42, 1000000], "reroll_price": 1,
            "xp_thresholds": [1, 2, 65535], "upgrade_prices": [1, 10, 90],
            "xp_discount": 0.5, "core_seconds": 58.25},
        "limits": {"vulnerability": 1.1, "jackpot_damage": 4902, "cores": 5,
            "singularities": 1, "pools": 14, "events_per_player_second": 0,
            "events_per_frame": 0, "lights": 0},
        "classes": {"mg": {"power_mult": 0.3, "pact_shots": 31}},
        "weapons": {"725": {"proc_mult": 2.5, "per_shot_only": true},
                    "1023": {"power_mult": 0, "pact_shots": 13}},
        "enchants": {"arc_lightning": {"enabled": false, "pack": 2,
                "parameters": {"lv1_radius": 301, "a_radius": 380, "b_exposure": 0.30},
                "style": {"primary": "#0283ef", "secondary":"#1081ff", "pulse":32, "speed":0.05}}}
    })";
    Check(ParseConfig(sample, loaded, error), "parse sparse override");
    Check(!loaded.enabled && !loaded.glint && !loaded.inherit && loaded.prices[2] == 1000000 &&
          loaded.xp[2] == 65535 && loaded.reroll == 1 && loaded.upgrade[0] == 1 &&
          loaded.discount == .5f && loaded.coreSeconds == 58.25f, "custom pricing and XP");
    Check(loaded.gravityLimit == 1 && loaded.coreLimit == 5 && loaded.poolLimit == 14 &&
          loaded.perSecond == 0 && loaded.perFrame == 0 && loaded.lights == 0 &&
          loaded.vulnerabilityCap == 1.1f && loaded.jackpotCap == 4902, "visual and damage limits");
    Check(loaded.entries[1] == Entry{false, 2, {0x0283ef, 0x1081ff, .05f, 32}}, "custom style and pool");
    Check(loaded.effects.arc.radius.first == 301 && loaded.effects.arc.a_radius == 380 &&
          loaded.effects.arc.b_exposure == .3f, "effect overrides assigned to the correct branch");
    Check(loaded.Rule(725, 4) == WeaponRule{2.5f, .3f, true, 31}, "weapon override inherits unset class settings");
    Check(loaded.Rule(1023, 5) == WeaponRule{1, 0, true, 13}, "last ID and explicit zero");
    Check(loaded.Rule(-1, 999) == defaults.classes[2] && loaded.Rule(1024, 5) == defaults.classes[5],
          "out-of-domain query does not access the table");
    Config other;
    Check(ParseConfig(SerializeConfig(loaded), other, error) && other == loaded, "complete override round trip");
    Check(defaults.Rule(725, 4).procMult == .5f && defaults.Rule(1, 1).powerMult == 1.2f &&
          defaults.Rule(1, 3).procMult == .7f && defaults.Rule(1, 0).procMult == 3 &&
          defaults.Rule(1, 2).procMult == 1 && defaults.Rule(1, 5).perShotOnly, "six default weapon classes");

    for (const auto& malformed : {"", "{{", "null", "[]", "{}", R"({"version":0})", R"({"version":2})",
            R"({"version":1.0})", R"({"version":"1"})", R"({"version":1,"version":1})",
            R"({"version":1,"enabled":1})", R"({"version":1,"enabled":true,"\u0065nabled":false})",
            R"({"version":1,"enabled\u0000":true})", R"({"version":1,"glint":null})",
            R"({"version":1,"other":{}})", R"({"version":1,"economy":false})"})
        Invalid(malformed);
    Invalid(std::string("{\"version\":1}") + '\0');
    Invalid(std::string("{\"version\":1,\"") + '\xff' + "\":false}");
    Invalid(std::string(custom::MaximumBytes + 1, ' '));
    Invalid(std::string(10000, '[') + "1" + std::string(10000, ']'));
    for (const auto& fragment : {
            R"("economy":{"pack_prices":[1,2]})", R"("economy":{"pack_prices":[1,2,0]})",
            R"("economy":{"upgrade_prices":[-1,1,3]})", R"("economy":{"reroll_price":1.1})",
            R"("economy":{"xp_thresholds":[1,2,65536]})", R"("economy":{"xp_discount":0.76})",
            R"("economy":{"core_seconds":301})", R"("limits":{"jackpot_damage":1e300})",
            R"("limits":{"events_per_frame":17})", R"("limits":{"events_per_player_second":9})",
            R"("limits":{"lights":5})", R"("limits":{"vulnerability":0.9})",
            R"("limits":{"pools":17})", R"("limits":{"singularities":9})", R"("limits":{"cores":0})",
            R"("classes":{"auto":{}})", R"("classes":{"rifle":{"per_shot_only":1}})",
            R"("classes":{"mg":{"pact_shots":0}})", R"("classes":{"sniper":{"power_mult":-1}})",
            R"("weapons":{"0":{"proc_mult":1}})", R"("weapons":{"01":{"proc_mult":1}})",
            R"("weapons":{"31":{"proc_mult":1}})", R"("weapons":{"99":{"power_mult":2}})",
            R"("weapons":{"1024":{"proc_mult":1}})", R"("weapons":{"-1":{"proc_mult":1}})",
            R"("weapons":{"12":null})", R"("weapons":{"12":{}})",
            R"("weapons":{"12":{"proc_mult":1},"12":{"proc_mult":2}})",
            R"("weapons":{"12":{"proc_mult":1,"proc_mult":2}})",
            R"("enchants":{"ghost":{}})", R"("enchants":{"arc_lightning":{"pack":4}})",
            R"("enchants":{"arc_lightning":{"parameters":{"typo":0}}})",
            R"("enchants":{"arc_lightning":{"style":{"speed":0}}})",
            R"("enchants":{"arc_lightning":{"style":{"primary":"#000000"}}})",
            R"("enchants":{"arc_lightning":{"style":{"secondary":"#ffffff00"}}})",
            R"("enchants":{"arc_lightning":{"style":{"secondary":"#zzzz00"}}})",
            R"("enchants":{"arc_lightning":{"style":{"pulse":33}}})",
            R"("enchants":{"blood_pact":{"parameters":{"a_duration":8,"a_cooldown":6}}})",
            R"("enchants":{"behead_refund":{"parameters":{"b_focus":5,"stacks":2}}})",
            R"("enchants":{"midas_bounty":{"parameters":{"lv3_coins":1.2}}})"})
        Invalid(std::string("{\"version\":1,") + fragment + "}");
    std::cout << "effect_fields=" << fields << " template_bytes=" << encoded.size() << "\n";
}

void HotReads()
{
    std::string error;
    const auto start = std::chrono::steady_clock::now();
    const auto count = allocations.load();
    unsigned sum{};
    for (unsigned i = 0; i < 500000; ++i)
    {
        const auto& snapshot = Settings();
        const auto rule = snapshot.Rule(int(i & 1023), int(i % 6));
        sum += rule.pactShots + int(rule.procMult * 10) + snapshot.entries[(i % Count) + 1].pack;
        sum += PollConfig(error) == SaveResult::Idle;
    }
    const auto used = allocations.load() - count;
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
    Check(!used && sum > 0, "no allocations on hot reads or idle poll");
    std::cout << "read_iterations=500000 allocations=" << used << " micros=" << elapsed << " checksum=" << sum << "\n";
}

void PreviousCatalog(const fs::path& base)
{
    const auto game = base / "previous-catalog";
    const auto file = Target(game);
    fs::create_directories(file.parent_path());
    // An operator can keep the old 24 entries and override prices and switches.
    std::string old = R"({"version":1,"enabled":true,"glint":false,)"
                      R"("economy":{"pack_prices":[41,43,53]},"enchants":{)";
    for (int id = 1; id <= 24; ++id)
    {
        if (id > 1) old += ',';
        old += '"';
        old += Key(id);
        old += "\":";
        old += id == 24 ? oldBomb : id == 3 ? oldAcid : R"({"enabled":true})";
    }
    old += "}}";
    Write(file, old);
    Config expected;
    expected.glint = false;
    expected.prices = {41, 43, 53};
    expected.entries[24].enabled = false;
    std::string error;
    Check(OpenConfig(game, error) && Settings() == expected && Read(file) == old,
          "opening the previous catalog inherits the new entry without rewriting the file");
    const auto& laser = Settings().entries[25];
    Check(std::string_view(Key(25)) == "laser_round" && laser.enabled && laser.pack == 2 &&
          Settings().effects.laser.a_damage == .5f && Settings().effects.laser.b_hits == 5,
          "laser round has its arsenal pack and both awakening parameters");
    Check(std::string_view(Key(26)) == "death_ray_round" && Settings().entries[26].enabled &&
          Settings().entries[26].pack == 2 && Settings().effects.deathRay.a_range == 224 &&
          Settings().effects.deathRay.b_radius == 96, "held beam defaults for 24 entries");
    Check(SaveSwitches(ConfigRevision(), true, true) && Wait(error) == SaveResult::Saved,
          "switches on the old catalog remain editable");
    CloseConfig();
    expected.glint = true;
    Check(OpenConfig(game, error) && Settings() == expected &&
          Read(file).find("laser_round") == std::string::npos &&
          Read(file).find(oldAcid) != std::string::npos && Read(file).find(oldBomb) != std::string::npos,
          "reopen inherits laser defaults and preserves prior custom overrides");
    CloseConfig();
    old.pop_back();
    old.pop_back();
    old += R"(,"laser_round":{"enabled":false,"pack":3,"style":{"primary":"#B8FF1C"},)"
           R"("parameters":{"b_hits":7,"damage":0.11,"a_spread":0.3}}}})";
    Write(file, old);
    Check(OpenConfig(game,error) && Read(file)==old && !Settings().entries[25].enabled &&
          Settings().entries[25].pack==3 && Settings().effects.laser.b_hits==7 &&
          Settings().effects.laser.damage==.11f && Settings().entries[25].style.primary==0xB8FF1C &&
          Settings().entries[26].enabled && Settings().effects.deathRay.damage==.06f,
          "25-entry file remains byte-exact with an independent held beam");
    Check(SaveSwitches(ConfigRevision(),true,true) && Wait(error)==SaveResult::Saved,
          "25-entry flags remain writable");
    CloseConfig();
    Check(OpenConfig(game,error) && Settings().glint && Settings().effects.laser.b_hits==7 &&
          Read(file).find("death_ray_round")==std::string::npos, "no forced rewrite or merge");
    CloseConfig();
    Config both;
    Check(ParseConfig(R"({"version":1,"enchants":{"laser_round":{"parameters":{"damage":0.06}},)"
                      R"("death_ray_round":{"parameters":{"damage":0.06}}}})",both,error) &&
          both.effects.laser.level_scale==3.5f && both.effects.deathRay.level_scale==2.5f &&
          both.effects.bounce.direct_mult==2 && both.effects.split.direct_mult==2 &&
          both.effects.beam.direct_mult==1.8f && both.effects.behead.direct_mult==1.4f &&
          both.effects.gravity.direct_mult==1.25f, "R17b parameters inherit balance without rewriting");
    Check(ParseConfig(R"({"version":1,"enchants":{"laser_round":{"parameters":{"level_scale":0}},)"
                      R"("ricochet_core":{"parameters":{"direct_mult":1}}}})",both,error) &&
          !both.effects.laser.level_scale && both.effects.bounce.direct_mult==1 &&
          both.effects.deathRay.level_scale==2.5f && both.effects.split.direct_mult==2,
          "optional per-enchantment rollback is independent");
    Check(ParseConfig(R"({"version":1,"enchants":{"laser_round":{"parameters":{"damage":0.08}},)"
                      R"("death_ray_round":{"enabled":false,"parameters":{"a_range":320,"b_radius":70}}}})",
                      both,error) && both.entries[25].enabled && !both.entries[26].enabled &&
          both.effects.laser.damage==.08f && both.effects.deathRay.damage==.06f &&
          both.effects.deathRay.a_range==320 && both.effects.deathRay.b_radius==70,
          "independent power, parameters and enable flags");
    Invalid(R"({"version":1,"enchants":{"death_ray_round":{"parameters":{"b_hits":5}}}})");
    Invalid(R"({"version":1,"enchants":{"laser_round":{"parameters":{"a_range":160}}}})");
}

void Persistence(const fs::path& base)
{
    std::string error;
    Check(!ConfigBusy() && ConfigRevision() == 0 && !Settings().enabled, "service closed on boot");
    Check(!SaveSwitches(0, true, true), "missing writer rejects edits");
    const auto root = base / L"first";
    fs::create_directories(Target(root).parent_path());
    const auto target = Target(root);
    const auto old = target.parent_path() / L"gameplay.json";
    const std::string legacy = R"({"version":7,"features":{}})";
    Write(old, legacy);
    custom::StoreError reason;
    auto gameplay = custom::SettingsStore::Open(root, reason);
    Check(gameplay && gameplay->Revision() == 1, "old store and new store can coexist");
    Check(OpenConfig(root, error), "first open creates template");
    Check(!OpenConfig(root, error) && ConfigRevision() == 1, "opening twice preserves active state");
    const auto content = Read(target);
    Check(content == SerializeConfig(Config{}), "template creation exact");
    Check(Settings() == Config{} && ConfigRevision() == 1 && !ConfigBusy(), "initial snapshot");
    Check(!SaveSwitches(1, true, true) && !SaveSwitches(0, false, false), "no-op and stale rejected");
    HotReads();

    bool illegal{true};
    std::thread other([&] { illegal = SaveSwitches(1, false, true); });
    other.join();
    Check(!illegal && !ConfigBusy(), "only owner thread may enqueue");
    Check(SaveSwitches(1, false, true), "disable queued");
    Check(ConfigBusy() && Settings().enabled && !SaveSwitches(1, false, false), "do not publish until receipt");
    Check(Wait(error) == SaveResult::Saved && !ConfigBusy() && !Settings().enabled &&
          Settings().glint && ConfigRevision() == 2, "commit and publish first edit");
    Check(PollConfig(error) == SaveResult::Idle, "single receipt");
    const auto disabled = Read(target);
    Check(disabled != content && Read(target.wstring() + L".bak1") == content, "backup preserves exact bytes");
    Check(SaveSwitches(2, true, false), "reenable while feature off");
    Check(Wait(error) == SaveResult::Saved && Settings().enabled && !Settings().glint &&
          ConfigRevision() == 3, "publish second edit");
    Check(Read(target.wstring() + L".bak1") == disabled && Read(target.wstring() + L".bak2") == content,
          "two distinct bounded backups");
    Check(Read(old) == legacy && !fs::exists(old.wstring() + L".bak1"), "gameplay bytes untouched");
    CloseConfig();
    Check(ConfigRevision() == 0 && !Settings().enabled, "close disables");
    Check(OpenConfig(root, error) && Settings().enabled && !Settings().glint, "persistent switches on restart");
    CloseConfig();
    for (const auto& entry : fs::directory_iterator(target.parent_path()))
        Check(entry.path().extension() != ".tmp", "no orphan temporary file");

    // Preserve user-authored formatting, UTF-8 BOM and escaped keys at root.
    const std::string prefix = "\xef\xbb\xbf/* { \"enabled\":false } */{\r\n"
        "\"version\":1, \"glint\":";
    const std::string middle = ", \"enchants\":{\"arc_lightning\":{\"enabled\":false}},"
        "\"\\u0065nabled\": ";
    const std::string suffix = ",\"limits\":{\"vulnerability\":1.2500} // 服主自定义\r\n}";
    const auto customRoot = base / L"自定义";
    const auto customFile = Target(customRoot);
    fs::create_directories(customFile.parent_path());
    Write(customFile, prefix + "true" + middle + "false" + suffix);
    Check(OpenConfig(customRoot, error) && !Settings().enabled && Settings().glint &&
          !Settings().entries[1].enabled && Settings().vulnerabilityCap == 1.25f, "owner custom file");
    Check(SaveSwitches(1, true, false), "two changes submitted in reversed key order");
    Check(Wait(error) == SaveResult::Saved, "metadata-preserving edit");
    Check(Read(customFile) == prefix + "false" + middle + "true" + suffix, "only two boolean values changed");
    Check(!Settings().entries[1].enabled && Settings().vulnerabilityCap == 1.25f, "no unrelated state change");
    CloseConfig();
    for (const auto& document : {R"({"version":1})", R"({"version":1,"enabled":true})",
            R"({"glint":true,"version":1})", R"({"enabled":true,"version":1,"glint":true})"})
    {
        Write(customFile, document);
        Check(OpenConfig(customRoot, error) && Settings().enabled && Settings().glint, "default-on omitted switches");
        Check(SaveSwitches(1, false, false), "insert missing top-level switches");
        CloseConfig();
        Check(OpenConfig(customRoot, error) && !Settings().enabled && !Settings().glint, "close drains authorized write");
        CloseConfig();
    }

    // Decline malformed overrides without rewriting the owner's file.
    const std::string invalid = R"({"version":1,"glint":true,"limits":{"lights":5}})";
    Write(customFile, invalid);
    Check(!OpenConfig(customRoot, error) && !error.empty() && !Settings().enabled &&
          ConfigRevision() == 0 && Read(customFile) == invalid, "invalid file fails closed and retained");
    Write(customFile, std::string(custom::MaximumBytes + 1, ' '));
    Check(!OpenConfig(customRoot, error) && !Settings().enabled, "oversized settings refused");

    // The longest menu edit must fit even when both switches were omitted.
    std::string boundary = R"({"version":1})";
    boundary.resize(custom::MaximumBytes, ' ');
    Write(customFile, boundary);
    Check(!OpenConfig(customRoot, error) && !Settings().enabled && Read(customFile) == boundary,
          "do not enable an otherwise readable file if a later menu edit would overflow");
    boundary = R"({"version":1,"enabled":false,"glint":false})";
    boundary.resize(custom::MaximumBytes, ' ');
    Write(customFile, boundary);
    Check(OpenConfig(customRoot, error) && SaveSwitches(1, true, true) && Wait(error) == SaveResult::Saved &&
          SaveSwitches(2, false, false) && Wait(error) == SaveResult::Saved && Read(customFile) == boundary,
          "permit the largest valid pair of switches");
    CloseConfig();

    // A different writer, stale external file, deny-delete handle, and shared
    // hard link must each fail without publishing or altering the old contents.
    Write(customFile, content);
    const auto lockPath = customFile.parent_path() / L"ammo_enchant.lock";
    HANDLE locked = CreateFileW(lockPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(locked != INVALID_HANDLE_VALUE, "fixture opens exclusive lock");
    Check(!OpenConfig(customRoot, error) && !Settings().enabled, "exclusive writer required");
    CloseHandle(locked);

    Check(OpenConfig(customRoot, error), "reopen after lock");
    Write(customFile, invalid);
    Check(SaveSwitches(1, false, false), "authorized before observing external change");
    Check(Wait(error) == SaveResult::Failed && !error.empty() && ConfigRevision() == 1 &&
          Settings().enabled && Read(customFile) == invalid, "external change refused");
    Write(customFile, content);
    locked = CreateFileW(customFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(locked != INVALID_HANDLE_VALUE, "deny-delete handle established");
    Check(SaveSwitches(1, false, false), "deny-delete attempt");
    Check(Wait(error) == SaveResult::Failed && Settings().enabled && ConfigRevision() == 1 &&
          Read(customFile) == content, "rename failure preserves last good disk and memory state");
    CloseHandle(locked);
    const auto peer = base / "test-only-shared";
    Check(CreateHardLinkW(peer.c_str(), customFile.c_str(), nullptr) != FALSE, "fixture tests actual shared file");
    Check(SaveSwitches(1, false, false) && Wait(error) == SaveResult::Failed &&
          Settings().enabled && Read(peer) == content && Read(customFile) == content,
          "revalidation rejects late hard link");
    CloseConfig();
    Check(!OpenConfig(customRoot, error) && Read(peer) == content, "reject shared target on startup");
    Check(!OpenConfig(base / L"unused/steamapps/common/Half-Life", error) &&
          !fs::exists(base / L"unused"), "reject protected location before any writes");
    Check(!OpenConfig(root / ".." / "first", error), "reject relative traversal");
    Check(!OpenConfig("relative", error), "reject relative root");
}
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2, "explicit new fixture directory required");
        const auto base = fs::absolute(argv[1]);
        Check(!fs::exists(base) && fs::create_directory(base), "fresh fixture required");
        Grammar();
        AcidAndBomb();
        Persistence(base);
        PreviousCatalog(base);
        std::cout << "checks=" << checks << " failures=0\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        CloseConfig();
        std::cerr << "check=" << checks << " field=" << fields << " error=" << e.what() << "\n";
        return 1;
    }
}
