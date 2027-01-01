// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/scenario/custom/settings.hpp"
#include <rapidjson/document.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>

namespace
{
thread_local bool observeAllocations{};
thread_local std::size_t allocations{};
int checks{}, failures{};
void Check(bool value, const char* text)
{
    ++checks;
    if (!value) { ++failures; std::cerr << "FAIL " << text << '\n'; }
}
void Require(bool value, const char* text)
{ Check(value, text); if (!value) throw std::runtime_error(text); }
}
void* operator new(std::size_t bytes)
{
    if (observeAllocations) ++allocations;
    if (auto* memory = std::malloc(bytes ? bytes : 1)) return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

namespace
{
namespace settings = csol::scenario::custom;
using namespace settings;

std::string Document(std::string_view features = {}, std::string_view values = {},
    std::string_view comments = R"({"features":{},"values":{}})")
{
    return "{\"version\":1,\"features\":{" + std::string(features) +
        "},\"values\":{" + std::string(values) + "},\"comments\":" + std::string(comments) + "}";
}
SnapshotPtr Read(std::string_view text)
{
    SnapshotPtr output; Error error;
    if (!Parse(text, output, error))
        throw std::runtime_error(error.field + ": " + error.message);
    return output;
}
void Reject(std::string_view text, const char* reason)
{
    auto old = Read(Document()); auto output = old; Error error;
    Check(!Parse(text, output, error), reason);
    Check(output == old && !error.message.empty(), "parse rejection preserves immutable published snapshot and diagnostic");
}
void Defaults()
{
    auto value = Read(Document());
    Check(value && value->Enabled(Feature::Kick), "kick defaults enabled");
    const auto oldRoom = Read(R"({"version":7,"features":{"special_infected":{"enabled":false,"comment":"keep","values":{}}}})");
    Check(oldRoom->Enabled(Feature::SpecialBoost) && oldRoom->Enabled(Feature::RaidDevices) &&
        !oldRoom->Enabled(Feature::SpecialInfected), "old rooms inherit both defaults without enabling automatic spawns");
    for (unsigned mask = 0; mask != 4; ++mask)
    {
        Draft draft(*oldRoom);
        Error error;
        SnapshotPtr snapshot;
        Require(draft.Set(Feature::SpecialBoost, bool(mask & 1), error) &&
            draft.Set(Feature::RaidDevices, bool(mask & 2), error) && draft.Finish(snapshot, error),
            "independent raid switches are accepted");
        const auto stored = Read(Serialize(*snapshot));
        Check(stored->Enabled(Feature::SpecialBoost) == bool(mask & 1) &&
            stored->Enabled(Feature::RaidDevices) == bool(mask & 2) &&
            !stored->Enabled(Feature::SpecialInfected) && stored->Comment(Feature::SpecialInfected) == "keep",
            "all four combinations preserve the existing director policy");
    }
    for (const auto& descriptor : Features())
    {
        Check(value->Enabled(descriptor.id) == descriptor.defaultValue, "feature getter matches documented transition default");
        Check(descriptor.id == Feature::Kick || descriptor.id == Feature::NightPlayerLights ||
            descriptor.id == Feature::ZombieGibs || descriptor.id == Feature::BlindBox ||
            descriptor.id == Feature::RandomHorde || descriptor.id == Feature::CofStart ||
            descriptor.id == Feature::ZombieKillMoneyCap || descriptor.id == Feature::NightEquipment ||
            descriptor.id == Feature::AmmoRefill || descriptor.id == Feature::LootCoins || !descriptor.defaultValue,
            "only the implemented and explicitly enabled features are on by default");
        Check(!descriptor.key.empty() && descriptor.key.size() <= 63 && descriptor.cvar.starts_with("csol_custom_"), "feature descriptor has bounded key and uniform cvar namespace");
        Check(FindFeature(descriptor.key) == descriptor.id, "feature key finds stable typed identity");
        Check(!value->Comment(descriptor.id).empty(), "default feature explanation is retained");
    }
    const auto grouped = Read(R"({"version":2,"features":{}})");
    for (const auto& snapshot : {value, grouped})
        Check(snapshot->Enabled(Feature::ZombieGibs) &&
            snapshot->Integer(Setting::ZombieGibChance) == 2 &&
            snapshot->Integer(Setting::ZombieGibHeadChance) == 50,
            "existing settings files default to 2 percent and 50 percent for weapon head kills");
    const auto disabled = Read(Document(R"("zombie_gibs":false)", R"("zombie_gib_chance":0,"zombie_gib_melee_head_chance":100)"));
    Check(!disabled->Enabled(Feature::ZombieGibs) && disabled->Integer(Setting::ZombieGibChance) == 0 &&
        disabled->Integer(Setting::ZombieGibHeadChance) == 100,
        "administrators can switch off gibs and persist both probability limits");
    Check(value->Integer(Setting::MiddaySeconds) == 180 && value->Integer(Setting::DuskSeconds) == 120,
        "authorized phase defaults are 180 and 120 seconds");

    Check(value->Integer(Setting::MasteryThreshold1) == 100 && value->Integer(Setting::MasteryThreshold2) == 200 &&
        value->Integer(Setting::MasteryThreshold3) == 300, "authorized mastery thresholds preserved");
    const auto migrated = Read(Document(R"("blind_box":false)",
        R"("blind_box_price_1":3000,"blind_box_price_2":6000,"blind_box_price_3":9000)"));
    Check(!migrated->Enabled(Feature::BlindBox) && migrated->Integer(Setting::BlindBoxPrice3) == 16000,
        "legacy default prices migrate while retaining administrator toggles");
    const auto oldPrices = [](int format, int middle, int top)
    {
        return Read("{\"version\":" + std::to_string(format) +
            R"(,"features":{"blind_box":{"enabled":true,"comment":"shop","values":{"blind_box_price_2":{"value":)" +
            std::to_string(middle) + R"(,"comment":""},"blind_box_price_3":{"value":)" +
            std::to_string(top) + R"(,"comment":"operator price"}}}}})");
    };
    for (const int format : {3, 4, 5, 6})
    {
        const auto previous = oldPrices(format, 6000, 30000);
        Check(previous->Integer(Setting::BlindBoxPrice3) == 16000 &&
            previous->Comment(Setting::BlindBoxPrice3) == "operator price", "former default supply price migrates");
        Check(oldPrices(format, 6000, 24000)->Integer(Setting::BlindBoxPrice3) == 24000 &&
            oldPrices(format, 18000, 30000)->Integer(Setting::BlindBoxPrice3) == 30000,
            "older customized price schedules remain valid");
    }
    Check(oldPrices(7, 6000, 30000)->Integer(Setting::BlindBoxPrice3) == 30000,
        "an explicit current-format price survives reload");
    const auto partial = Read(Document({}, R"("blind_box_price_1":1000)"));
    Check(partial->Integer(Setting::BlindBoxPrice3) == 9000,
        "partial legacy tuning retains omitted legacy prices");
    const auto explicitPrice = Read(R"({"version":3,"features":{"blind_box":{"enabled":true,"comment":"","values":{"blind_box_price_3":{"value":9000,"comment":""}}}}})");
    Check(Read(Serialize(*explicitPrice))->Integer(Setting::BlindBoxPrice3) == 9000,
        "version 3 preserves an intentional override to the former price");
    Check(value->Integer(Setting::NightLanternPrice) == 1500 && value->Integer(Setting::NightFlarePrice) == 300,
        "lighting equipment uses the specified defaults");
    Check(value->Enabled(Feature::AmmoRefill) && value->Integer(Setting::AmmoRefillPrice) == 2000,
        "the ammo refill defaults to enabled with a fixed 2000 price");
    Check(value->Integer(Setting::LootCoinsMin1) == 1 && value->Integer(Setting::LootCoinsMax1) == 10 &&
        value->Integer(Setting::LootCoinsMin2) == 10 && value->Integer(Setting::LootCoinsMax2) == 50 &&
        value->Integer(Setting::LootCoinsMax7) == 1000, "default coin rewards follow the requested bounds");
    Check(value->Enabled(Feature::CofStart) && value->Integer(Setting::CofStartReserveMin) == 200 &&
        value->Integer(Setting::CofStartReserveMax) == 400, "default opening reserve is 200 to 400");
    Reject(Document({}, R"("cof_start_reserve_min":401)"), "opening reserve range must be ordered");
    const auto fixedStart = Read(Document({}, R"("cof_start_reserve_min":333,"cof_start_reserve_max":333)"));
    Check(fixedStart->Integer(Setting::CofStartReserveMin) == 333 &&
        fixedStart->Integer(Setting::CofStartReserveMax) == 333, "administrators can fix both endpoints");
    Reject(Document({}, R"("loot_coins_max_1":1001)"), "loot reward never exceeds a thousand");
    Reject(Document({}, R"("loot_coins_min_2":51)"), "inverted live reward range cannot be saved");
    Check(value->Number(Setting::MasteryReload1) == .85 && value->Integer(Setting::DamageRefundMaximumPerMonster) == 1000 &&
        value->Comment(Setting::MasteryReload1).find("GoldCraft自定义默认") != std::string_view::npos,
        "explicit custom balance defaults retain their provenance");
    Check(!value->Number(Setting::SprintMaximum), "absent optional maximum uses the original StandAlone consumer default");
    for (const auto& descriptor : Settings())
    {
        Check(!descriptor.key.empty() && descriptor.key.size() <= 63 && descriptor.cvar.starts_with("csol_custom_"), "numeric descriptor has bounded key and matching cvar namespace");
        Check(std::isfinite(descriptor.minimum) && std::isfinite(descriptor.maximum) && descriptor.minimum <= descriptor.maximum,
            "every numeric menu range is finite and ordered");
        Check(FindSetting(descriptor.key) == descriptor.id, "numeric key finds stable typed identity");
        Check(!value->Comment(descriptor.id).empty(), "default numeric explanation is retained");
    }
    Check(!FindFeature("time_cycle;quit") && !FindSetting("../../config"), "unknown key/path/command strings are not identities");
    Check(!value->Enabled(static_cast<Feature>(255)) && !value->Number(static_cast<Setting>(255)), "invalid enum reads are bounded");
}
void InputValidation()
{
    Reject("", "empty JSON rejected");
    Reject(std::string(MaximumBytes + 1, ' '), "oversized JSON rejected");
    Reject(std::string("{\"version\":1,\0}", 16), "embedded NUL rejected");
    Reject("{}", "required envelope rejected when missing");
    Reject(R"({"version":1,"features":{},"values":{}})", "persistent comments object is required");
    Reject(R"({"version":2,"features":{},"values":{},"comments":{"features":{},"values":{}}})", "unsupported version rejected");
    Reject(R"({"version":1.0,"features":{},"values":{},"comments":{"features":{},"values":{}}})", "floating version does not truncate to integer");
    Reject(R"({"version":1,"version":1,"features":{},"values":{},"comments":{"features":{},"values":{}}})", "duplicate root field rejected");
    Reject(Document(R"("kick":true,"kick":false)"), "duplicate feature rejected");
    Reject(Document(R"("kick":1)"), "numeric boolean rejected");
    Reject(Document(R"("bogus":true)"), "unknown feature rejected");
    Reject(Document({}, R"("midday_seconds":180,"midday_seconds":181)"), "duplicate numeric field rejected");
    Reject(Document({}, R"("midday_seconds":1.5)"), "fractional integer rejected");
    Reject(Document({}, R"("midday_seconds":true)"), "boolean numeric field rejected");
    Reject(Document({}, R"("midday_seconds":"180")"), "string numeric field rejected");
    Reject(Document({}, R"("midday_seconds":null)"), "null does not erase optional numeric field");
    Reject(Document({}, R"("midday_seconds":1e309)"), "overflowing real rejected");
    Reject(Document({}, R"("midday_seconds":NaN)"), "NaN rejected");
    Reject(Document({}, R"("midday_seconds":Infinity)"), "infinite value rejected");
    Reject(Document({}, R"("horde_probability":1.01)"), "probability cannot exceed one");
    Reject(Document({}, R"("unknown_value":1)"), "unknown numeric setting rejected");
    Reject(Document({}, {}, R"({"features":{"kick":"a","kick":"b"},"values":{}})"), "duplicate explanatory key rejected");
    Reject(Document({}, {}, R"({"features":{"bogus":"a"},"values":{}})"), "unknown explanatory identity rejected");
    Reject(Document({}, {}, R"({"features":{"kick":3},"values":{}})"), "numeric explanation rejected");
    Reject(Document({}, {}, R"({"features":{},"values":{},"other":{}})"), "unknown comments container rejected");
    std::string invalidUtf8 = Document(); invalidUtf8.insert(1, std::string(1, char(0xff)));
    Reject(invalidUtf8, "invalid UTF8 JSON rejected");
    Check(Read("//说明\n" + Document(R"("time_cycle":true)") + "\n/*结束*/")->Enabled(Feature::TimeCycle),
        "line and block comments parse while standalone time cycle uses authorized defaults");
}
void RoundTrip()
{
    const auto source = Read(Document(R"("kick":false,"blind_box":false)", R"("blind_box_price_1":10,"blind_box_price_2":20,"blind_box_price_3":30)",
        R"({"features":{"kick":"踢击可再次开启；不是永久删除"},"values":{"blind_box_price_1":"CS金钱\n第一档"}})"));
    const auto serialized = Serialize(*source);
    const auto restored = Read(serialized);
    Check(!restored->Enabled(Feature::Kick) && restored->Integer(Setting::BlindBoxPrice1) == 10,
        "disabled feature retains authored numeric parameters across serialization");
    Check(restored->Comment(Feature::Kick) == "踢击可再次开启；不是永久删除" &&
        restored->Comment(Setting::BlindBoxPrice1) == "CS金钱\n第一档", "persistent Chinese explanatory strings roundtrip exactly");
    Draft edit(*restored); Error error;
    Require(edit.Set(Feature::Kick, true, error), "typed feature can be re-enabled");
    Require(edit.Set(Feature::BlindBox, true, error), "blind box draft activation accepted pending whole validation");
    SnapshotPtr next; Require(edit.Finish(next, error), "complete increasing three-price draft publishes");
    Check(next->Enabled(Feature::Kick) && next->Enabled(Feature::BlindBox) && !restored->Enabled(Feature::BlindBox),
        "published snapshot is immutable after cold draft edits");
    Require(edit.Set(Feature::BlindBox, false, error), "feature toggle can be disabled again");
    Require(edit.Finish(next, error), "disabled complete draft publishes");
    Check(next->Integer(Setting::BlindBoxPrice3) == 30 && !next->Enabled(Feature::BlindBox), "disable preserves prior price and remains reversible");
}
std::string Grouped(std::string_view groups)
{ return "{\"version\":2,\"features\":{" + std::string(groups) + "}}"; }
void HordeSettings()
{
    const auto defaults = [](const SnapshotPtr& s)
    {
        Check(s->Enabled(Feature::RandomHorde) && s->Number(Setting::HordeIntervalSeconds) == 15 &&
            s->Number(Setting::HordeProbability) == .05 && s->Number(Setting::HordeDurationSeconds) == 30 &&
            s->Integer(Setting::HordeExtraZombies) == 200, "horde defaults are independent and usable");
    };
    defaults(Read(Document()));
    defaults(Read(Grouped({})));
    // R13b through R14f serialized all four values, even without an admin edit.
    const std::string former = R"({"version":7,"features":{"random_horde":{"enabled":true,
        "comment":"全天随机尸潮。无需开启昼夜或阶段怪量，首只普通怪刷出时显示一次调侃提示。","values":{
        "horde_interval_seconds":{"value":60,"comment":"从首次重复刷怪、上次抽样未命中或上次尸潮结束起计时，默认间隔 60 秒。"},
        "horde_probability":{"value":0.05,"comment":"每次抽样触发概率，取值 0 至 1，默认 0.05（5%）。"},
        "horde_duration_seconds":{"value":30,"comment":"每次尸潮持续秒数，默认 30 秒。结束后保留存活怪物。"},
        "horde_extra_zombies":{"value":200,"comment":"尸潮期增加的普通怪额度，波次怪合计最多 200 只。默认放宽至上限，仍按地图点位和节奏刷怪。"}}}}})";
    const auto change = [&](std::string_view oldText, std::string_view newText)
    {
        auto text = former;
        text.replace(text.find(oldText), oldText.size(), newText);
        return Read(text);
    };
    const auto upgraded = Read(former);
    defaults(upgraded);
    defaults(Read(Serialize(*upgraded)));
    Check(upgraded->Comment(Setting::HordeIntervalSeconds).find("15 秒") != std::string_view::npos,
        "the new interval is documented on the next save");
    const auto oldOff = change("true", "false");
    Check(!oldOff->Enabled(Feature::RandomHorde) && oldOff->Number(Setting::HordeIntervalSeconds) == 60,
        "an explicitly disabled former group stays disabled with its old interval");
    Check(change("60,", "12.5,")->Number(Setting::HordeIntervalSeconds) == 12.5,
        "custom fractional interval is preserved");
    Check(change("0.05,", "0.10,")->Number(Setting::HordeIntervalSeconds) == 60 &&
        change("30,", "45,")->Number(Setting::HordeIntervalSeconds) == 60 &&
        change("200,", "80,")->Number(Setting::HordeIntervalSeconds) == 60 &&
        change("全天随机尸潮", "自定尸潮")->Number(Setting::HordeIntervalSeconds) == 60 &&
        change("默认 30 秒", "服主设定")->Number(Setting::HordeIntervalSeconds) == 60 &&
        change("默认间隔 60 秒", "保留间隔")->Number(Setting::HordeIntervalSeconds) == 60,
        "custom values or notes disqualify an old group from the automatic change");
    Check(Read(Grouped(R"("random_horde":{"enabled":true,"comment":"","values":{
        "horde_interval_seconds":{"value":60,"comment":""}}})"))->Number(Setting::HordeIntervalSeconds) == 60 &&
        Read(Document({}, R"("horde_interval_seconds":60)"))->Number(Setting::HordeIntervalSeconds) == 60,
        "partial and flat explicit intervals remain authoritative");
    Draft reset(*upgraded); Error editError; SnapshotPtr saved;
    Require(reset.Set(Setting::HordeIntervalSeconds, 60, editError) && reset.Finish(saved, editError),
        "admin may reselect the old interval");
    Check(Read(Serialize(*saved))->Number(Setting::HordeIntervalSeconds) == 60,
        "a deliberate return to sixty seconds survives reopening");
    auto invalid = former;
    invalid.replace(invalid.find("200,"), 4, "200.0,");
    Reject(invalid, "an integer field still rejects a fractional JSON representation");
    const std::string legacy = Grouped(R"("random_horde":{"enabled":false,
        "comment":"永夜随机尸潮；阶段怪量开启后，尸潮期间放宽普通怪上限。","values":{
        "horde_interval_seconds":{"value":null,"comment":"永夜首次重复刷怪、上次未触发或上次尸潮结束后的抽样间隔，单位秒。"},
        "horde_probability":{"value":null,"comment":"每次抽样尸潮概率，取值0至1。"},
        "horde_duration_seconds":{"value":null,"comment":"单次尸潮放宽普通怪上限的持续秒数。"},
        "horde_extra_zombies":{"value":8,"comment":"尸潮期间增加的普通怪上限，默认8；仍受地图普通怪池限制。"}}})");
    const auto migrated = Read(legacy);
    defaults(migrated);
    defaults(Read(Serialize(*migrated)));
    defaults(Read(Grouped(R"("random_horde":{"enabled":false,
        "comment":"随机尸潮；间隔、0到1概率和持续时间必须明确。","values":{
        "horde_interval_seconds":{"value":null,"comment":"随机尸潮抽样间隔秒数，必须为正。"},
        "horde_probability":{"value":null,"comment":"每次抽样尸潮概率，0到1而非百分整数。"},
        "horde_duration_seconds":{"value":null,"comment":"单次尸潮持续秒数，必须为正。"}}})")));
    auto edited = legacy;
    edited.replace(edited.find("null"), 4, "45");
    const auto manual = Read(Serialize(*Read(edited)));
    Check(!manual->Enabled(Feature::RandomHorde) && manual->Number(Setting::HordeIntervalSeconds) == 45 &&
        manual->Number(Setting::HordeProbability) == .05 && manual->Integer(Setting::HordeExtraZombies) == 8,
        "any edited numeric value keeps the old explicit switch and extra amount");
    Check(!Read(Document(R"("random_horde":false)"))->Enabled(Feature::RandomHorde) &&
        !Read(Grouped(R"("random_horde":{"enabled":false,"comment":"服主关闭","values":{}})"))->Enabled(Feature::RandomHorde),
        "explicitly disabled configurations remain disabled");
    for (const int probability : {0,1})
    {
        auto data = Document(R"("random_horde":true)", R"("horde_interval_seconds":2,"horde_duration_seconds":9,"horde_extra_zombies":0,"horde_probability":)" + std::to_string(probability));
        const auto configured = Read(Serialize(*Read(data)));
        Check(configured->Number(Setting::HordeProbability) == probability &&
            configured->Number(Setting::HordeIntervalSeconds) == 2 && configured->Number(Setting::HordeDurationSeconds) == 9 &&
            configured->Integer(Setting::HordeExtraZombies) == 0, "explicit endpoints and zero extra round-trip");
    }
    Reject(Document({}, R"("horde_interval_seconds":0)"), "no zero delay");
    Reject(Document({}, R"("horde_duration_seconds":0)"), "no empty duration");
    Reject(Document({}, R"("horde_probability":-0.01)"), "no negative probability");
}
void GroupedVersion2()
{
    const auto legacy = Read(Document(R"("kick":false)", R"("blind_box_price_1":10,"blind_box_price_2":20,"blind_box_price_3":30)",
        R"({"features":{"kick":"踢击说明就在开关旁"},"values":{"sprint_maximum":"暂未设置；保留说明","blind_box_price_1":"第一档价格"}})"));
    const auto text = Serialize(*legacy);
    rapidjson::Document document;
    document.Parse(text.data(), text.size());
    Require(!document.HasParseError() && document.IsObject(), "generated single JSON is valid UTF8 JSON");
    Require(document.MemberCount() == 2 && document.HasMember("version") && document["version"].IsInt() &&
        document["version"].GetInt() == 7 && document.HasMember("features") && document["features"].IsObject(),
        "canonical file has only version7 and grouped features root");
    const auto restored = Read(text);
    Check(document["features"].MemberCount() == FeatureCount, "single generated file includes every feature once");
    for (const auto& feature : Features())
    {
        const std::string key(feature.key);
        Require(document["features"].HasMember(key.c_str()), "generated group uses existing stable feature key");
        const auto& group = document["features"][key.c_str()];
        const bool blindBox = feature.id == Feature::BlindBox;
        const bool cofStart = feature.id == Feature::CofStart;
        Require(group.IsObject() && group.MemberCount() == ((blindBox || cofStart) ? 4u : 3u) &&
            group.HasMember("pools") == blindBox && group.HasMember("weights") == cofStart && group.HasMember("enabled") &&
            group.HasMember("comment") && group.HasMember("values"), "feature toggle explanation and values are colocated");
        Check(group["enabled"].IsBool() && group["comment"].IsString() && group["values"].IsObject(),
            "group uses editable boolean and adjacent prose without a comments lookup");
        Check(restored->Enabled(feature.id) == legacy->Enabled(feature.id) &&
            restored->Comment(feature.id) == legacy->Comment(feature.id), "version1 feature and Chinese explanation migrate without loss");
        unsigned expected{};
        for (const auto& setting : Settings())
        {
            if (setting.feature != feature.id) continue;
            ++expected;
            const std::string name(setting.key);
            Require(group["values"].HasMember(name.c_str()), "numeric setting is emitted inside its descriptor feature");
            const auto& leaf = group["values"][name.c_str()];
            Check(leaf.IsObject() && leaf.MemberCount() == 2 && leaf.HasMember("value") && leaf.HasMember("comment") &&
                leaf["comment"].IsString(), "numeric value and explanation are adjacent in one object");
            Check(restored->Number(setting.id) == legacy->Number(setting.id) &&
                restored->Comment(setting.id) == legacy->Comment(setting.id), "version1 numbers absence and prose roundtrip through grouped format");
            Check(legacy->Number(setting.id).has_value() ? leaf["value"].IsNumber() : leaf["value"].IsNull(),
                "optional absence is visible as null without inventing a numeric default");
        }
        Check(group["values"].MemberCount() == expected, "group contains only parameters belonging to this feature");
    }
    Check(text.find("GoldCraft自定义默认") != std::string::npos && text.find("\"comments\"") == std::string::npos,
        "custom-default provenance remains local and no second explanation mapping is emitted");
    Check(Serialize(*restored) == text, "canonical grouped serialization is stable after readback");
    Check(Read(Grouped(""))->Integer(Setting::MiddaySeconds) == 180, "omitted groups keep declared defaults");
    Check(Read(Grouped(R"("time_cycle":{"enabled":true,"comment":"昼夜时长","values":{"midday_seconds":{"value":240,"comment":"正午改为四分钟"}}})"))->Integer(Setting::MiddaySeconds) == 240,
        "direct single-file grouped edit changes its actual typed setting");
    Check(!Read(Grouped(R"("cof_sprint":{"enabled":false,"comment":"体力","values":{"sprint_maximum":{"value":null,"comment":"未填体力"}}})"))->Number(Setting::SprintMaximum),
        "disabled optional null remains absent on readback");
    Reject(R"({"version":2,"features":{},"comments":{}})", "grouped root rejects separate comments mapping");
    Reject(R"({"version":2,"features":{},"values":{}})", "grouped root rejects separate values mapping");
    Reject(R"({"version":2,"version":2,"features":{}})", "grouped duplicate version rejected");
    Reject(R"({"version":2,"features":{},"features":{}})", "grouped duplicate features root rejected");
    Reject(R"({"version":2.0,"features":{}})", "grouped version must be integer2");
    Reject(R"({"version":8,"features":{}})", "future unsupported format rejected");
    Reject(Grouped(R"("unknown":{"enabled":false,"comment":"x","values":{}})"), "unknown grouped feature rejected");
    Reject(Grouped(R"("kick":{"enabled":true,"comment":"x","values":{}},"kick":{"enabled":false,"comment":"y","values":{}})"), "duplicate grouped feature rejected");
    Reject(Grouped(R"("kick":true)"), "flat feature boolean rejected in version2");
    Reject(Grouped(R"("kick":{"enabled":1,"comment":"x","values":{}})"), "grouped numeric enabled rejected");
    Reject(Grouped(R"("kick":{"enabled":true,"comment":1,"values":{}})"), "grouped nonstring feature prose rejected");
    Reject(Grouped(R"("kick":{"enabled":true,"comment":"x","values":[]})"), "grouped values array rejected");
    Reject(Grouped(R"("kick":{"enabled":true,"comment":"x"})"), "present group requires its values container");
    Reject(Grouped(R"("kick":{"enabled":true,"comment":"x","values":{},"other":0})"), "unknown group field rejected");
    Reject(Grouped(R"("kick":{"enabled":true,"enabled":false,"comment":"x","values":{}})"), "duplicate enabled group field rejected");
    Reject(Grouped(R"("kick":{"enabled":true,"comment":"x","values":{"midday_seconds":{"value":180,"comment":"wrong group"}}})"), "known parameter in a different feature group rejected");
    Reject(Grouped(R"("kick":{"enabled":true,"comment":"x","values":{"unknown":{"value":1,"comment":"x"}}})"), "unknown grouped parameter rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":180}})"), "flat grouped numeric value rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":180,"comment":"a"},"midday_seconds":{"value":181,"comment":"b"}}})"), "duplicate grouped parameter rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":180,"value":181,"comment":"a"}}})"), "duplicate numeric leaf field rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":180,"comment":"a","other":0}}})"), "unknown numeric leaf field rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":180}}})"), "present numeric object requires colocated explanation");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":1.5,"comment":"a"}}})"), "grouped fractional integer rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":true,"comment":"a"}}})"), "grouped boolean numeric value rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":null,"comment":"a"}}})"), "null cannot erase a declared numeric default");
    const auto originalSprint=Read(Grouped(R"("cof_sprint":{"enabled":true,"comment":"x","values":{"sprint_maximum":{"value":null,"comment":"a"}}})"));
    Check(originalSprint&&originalSprint->Enabled(Feature::CofSprint)&&originalSprint->Number(Setting::SprintCostPerUnit)==.1,
        "enabled grouped StandAlone configuration uses known original defaults when optional values are absent");
    Reject(Grouped(R"("cof_sprint":{"enabled":true,"comment":"x","values":{"sprint_drain_per_second":{"value":10,"comment":"old unit"}}})"),
        "enabled grouped configuration cannot reinterpret a legacy per-second cost as distance");
    Reject(Grouped(R"("cof_sprint":{"enabled":false,"comment":"x","values":{"sprint_maximum":{"value":"100","comment":"a"}}})"), "grouped numeric string rejected");
    Reject(Grouped(R"("cof_sprint":{"enabled":false,"comment":"x","values":{"sprint_maximum":{"value":100,"comment":false}}})"), "grouped nonstring numeric explanation rejected");
    Reject(Grouped(R"("time_cycle":{"enabled":false,"comment":"x","values":{"midday_seconds":{"value":0,"comment":"a"}}})"), "grouped range validation remains strict");
}
void CheckCsolPoolUpgrade()
{
    const auto defaults = Read(Document());
    const auto pool = defaults->Pool(BlindBox::Csol);
    Require(pool.size() >= 24 && pool[23].weapon == "chainsaw" && pool[23].weight == 1,
        "the chainsaw follows the original and Balrog rewards");
    Require(pool.size() == 26 && pool[24].weapon == "janus1" && pool[25].weapon == "sfsniper" &&
        pool[24].weight == 1 && pool[25].weight == 1, "JANUS-1 and Thunderbolt are eligible factory rewards");
    struct FormerPool { std::size_t size; char version; };
    constexpr FormerPool formerPools[]{{13, '3'}, {15, '3'}, {23, '4'}, {24, '5'}};
    for (const auto [oldSize, format] : formerPools)
    {
        Draft draft;
        Error error;
        Require(draft.SetPool(BlindBox::Csol, pool.first(oldSize), error) &&
            draft.SetComment(BlindBox::Csol, "服主说明", error), "prepare a previous stock lineup");
        SnapshotPtr configured;
        Require(draft.Finish(configured, error), "persist an explicitly chosen lineup");
        auto current = Serialize(*configured);
        Check(Read(current)->Pool(BlindBox::Csol).size() == oldSize, "new documents keep the explicit old lineup");
        const auto version = current.find("\"version\": 7");
        Require(version != std::string::npos, "locate the serialized schema version");
        auto& oldVersion = current[version + std::string_view("\"version\": ").size()];
        oldVersion = format == '3' ? '4' : '3';
        Check(Read(current)->Pool(BlindBox::Csol).size() == oldSize,
            "a lineup from a different format remains an explicit choice");
        oldVersion = format;
        const auto upgraded = Read(current);
        Check(upgraded->Pool(BlindBox::Csol).size() == pool.size() &&
            upgraded->Comment(BlindBox::Csol) == "服主说明", "migrate factory entries and keep the owner's comment");
        auto reordered = current;
        const auto first = reordered.find("skull1");
        const auto second = reordered.find("skull2");
        Require(first != std::string::npos && second != std::string::npos, "locate two entries in the test pool");
        std::swap(reordered[first + 5], reordered[second + 5]);
        const auto parsedOrder = Read(reordered);
        const auto customOrder = parsedOrder->Pool(BlindBox::Csol);
        Check(customOrder.size() == oldSize && customOrder[1].weapon == "skull2" && customOrder[2].weapon == "skull1",
            "a reordered former default preserves the owner's selection");
        const auto weight = current.find("\"weight\": 1", current.find("\"weapon\": \"skull2\""));
        Require(weight != std::string::npos, "locate an original CSOL reward weight");
        for (const char edited : {'0', '7'})
        {
            current[weight + std::string_view("\"weight\": ").size()] = edited;
            const auto custom = Read(current);
            Check(custom->Pool(BlindBox::Csol).size() == oldSize &&
                custom->Pool(BlindBox::Csol)[2].weight == unsigned(edited - '0'),
                "disabled and reweighted legacy lineups stay explicit");
        }
    }
}

void BlindBoxPools()
{
    CheckCsolPoolUpgrade();
    const auto groupedPools = [](std::string_view pools) {
        return Grouped(std::string(R"("blind_box":{"enabled":true,"comment":"盲盒","values":{},"pools":)") +
            std::string(pools) + '}');
    };
    const auto defaults = Read(Document());
    for (const auto& box : BlindBoxes())
    {
        Check(FindBlindBox(box.key) == box.id && !defaults->Pool(box.id).empty() &&
            !defaults->Comment(box.id).empty(), "legacy documents receive a default pool for each category");
    }
    const auto edited = Read(groupedPools(R"({"cof":{"comment":"客串权重","weapons":[{"weapon":"cof_glock","weight":0},{"weapon":"cof_p345","weight":17}]},"cs16":{"comment":"暂停发放","weapons":[]}})"));
    const auto restored = Read(Serialize(*edited));
    const auto cof = restored->Pool(BlindBox::Cof);
    Check(cof.size() == 2 && cof[0].weapon == "cof_glock" && cof[0].weight == 0 &&
        cof[1].weapon == "cof_p345" && cof[1].weight == 17 && restored->Comment(BlindBox::Cof) == "客串权重",
        "weights, disabled entries and Chinese explanations survive save and reload");
    Check(restored->Pool(BlindBox::CounterStrike).empty() && !restored->Pool(BlindBox::Csol).empty(),
        "explicitly empty and omitted reward pools have distinct meanings");
    Reject(groupedPools(R"({"csol":{"comment":"x","weapons":[{"weapon":"k3","weight":1},{"weapon":"k3","weight":2}]}})"),
        "duplicate catalog alias cannot silently increase the configured weight");
    Reject(groupedPools(R"({"csol":{"comment":"x","weapons":[{"weapon":"k3","weight":1000001}]}})"),
        "a reward weight above the bound is rejected");
    Reject(groupedPools(R"({"csol":{"comment":"x","weapons":[{"weapon":"k3","weight":0.5}]}})"),
        "fractional weight is rejected");
}
void CofStartWeights()
{
    const auto groupedWeights = [](std::string_view weights) {
        return Grouped(std::string(R"("cof_start":{"enabled":true,"comment":"开局装备","values":{},"weights":)") +
            std::string(weights) + '}');
    };
    const auto defaults = Read(Document());
    const auto tuned = Read(groupedWeights(R"({"cof_mp5":73,"cof_glock":0,"cof_nightstick":19,"cof_rifle":1000000})"));
    Draft edit(*tuned);
    Error error;
    Require(edit.Set(Setting::CofStartReserveMin, 250, error), "edit the menu-controlled reserve");
    SnapshotPtr saved;
    Require(edit.Finish(saved, error), "the menu edit copies the opening weights");
    const auto restored = Read(Serialize(*saved));
    Check(restored->Integer(Setting::CofStartReserveMin) == 250, "the reserve edit persists with opening weights");
    const auto check = [&](int id, std::uint32_t expected) {
        Check(defaults->CofStartWeight(id) == 1, "each registered opening weapon defaults to equal weight");
        Check(tuned->CofStartWeight(id) == expected && restored->CofStartWeight(id) == expected,
            "relative opening weight survives save, menu edits and reload");
    };
    for (const auto& firearm : guest::cof::Firearms)
        check(firearm.hostId, firearm.identity == guest::cof::Firearm::MP5 ? 73 :
            firearm.identity == guest::cof::Firearm::Glock ? 0 : 1);
    for (const auto& item : guest::cof::arsenal::Items)
        check(item.id, item.id == guest::cof::arsenal::Nightstick ? 19 :
            item.id == guest::cof::arsenal::Rifle ? MaximumCofStartWeight : 1);
    Check(restored->CofStartWeight(-1) == 0 && restored->CofStartWeight(28) == 0,
        "other weapons have no opening CoF weight");
    Reject(groupedWeights(R"({"ak47":1})"), "only known CoF aliases are accepted");
    Reject(groupedWeights(R"({"cof_mp5":1,"cof_mp5":2})"), "duplicate aliases are rejected");
    Reject(groupedWeights(R"({"cof_mp5":-1})"), "negative weights are rejected");
    Reject(groupedWeights(R"({"cof_mp5":1.5})"), "fractional weights are rejected");
    Reject(groupedWeights(R"({"cof_mp5":1000001})"), "out-of-range weights are rejected");
    Reject(groupedWeights(R"([{"cof_mp5":1}])"), "opening weights require a JSON object");
}
void FeatureRequirements()
{
    for (const auto& descriptor : Features())
    {
        if (descriptor.id != Feature::ZombiePopulation) continue;
        const std::string enabled = "\"" + std::string(descriptor.key) + "\":true";
        Reject(Document(enabled), "enabling feature with unknown required parameters is explicit failure");
    }
    const auto blood = Read(R"({"version":2,"features":{"blood":{"enabled":true,"comment":"legacy blood","values":{"blood_lifetime_seconds":{"value":null,"comment":"old"},"blood_maximum":{"value":null,"comment":"old"}}}}})");
    Check(blood->Enabled(Feature::Blood) && blood->Number(Setting::BloodSplashRadius) == 128,
        "legacy null blood limits do not affect permanent stains");
    Check(Read(Document(R"("blood":true)", R"("blood_lifetime_seconds":5,"blood_maximum":32)"))->Enabled(Feature::Blood),
        "legacy flat configurations also load without the retired limits");
    const auto serialized = Serialize(*blood);
    Check(serialized.find("blood_lifetime_seconds") == std::string::npos &&
        serialized.find("blood_maximum") == std::string::npos &&
        Read(serialized)->Comment(Feature::Blood) == "legacy blood",
        "saving omits retired limits and preserves the feature explanation");
    Check(Read(Document(R"("blood":true)", R"("blood_splash_radius":0)"))->Number(Setting::BloodSplashRadius) == 0,
        "zero radius leaves only the zombie body stain");
    Check(Read(Document(R"("cof_sprint":true)"))->Enabled(Feature::CofSprint),
        "StandAlone omitted parameters retain recovered consumer defaults; legacy fields remain rejected separately");
    Reject(Document(R"("blind_box":true)", R"("blind_box_price_1":30,"blind_box_price_2":20,"blind_box_price_3":40)"),
        "three blind box prices must be strictly increasing");
    Reject(Document({}, R"("mastery_threshold_1":100,"mastery_threshold_2":100)"), "mastery thresholds remain strictly increasing even while disabled");
    Check(Read(Document(R"("damage_refund_cap":true)", R"("damage_refund_max_per_monster":500)"))->Enabled(Feature::DamageRefundCap),
        "explicit per-player-victim cap enables without a fabricated scope field");
    Check(Read(Document(R"("mastery":true)", R"("mastery_reload_1":0.9,"mastery_reload_2":0.8,"mastery_damage_2":1.1,"mastery_damage_3":1.2,"mastery_fire_rate_3":1.1)"))->Enabled(Feature::Mastery),
        "complete exact per-stage mastery fields enable with authored thresholds");
    Reject(Document({}, R"("mastery_multiplier_1":2)"), "obsolete one-multiplier mastery shortcut rejected");
    Reject(Document({}, R"("refund_cap_scope":1)"), "obsolete speculative refund scope rejected");
}
void DraftValidation()
{
    auto old = Read(Document()); Draft draft(*old); Error error;
    Check(!draft.Set(static_cast<Feature>(255), true, error), "invalid feature enum edit rejected");
    Check(!draft.Set(static_cast<Setting>(255), 1, error), "invalid setting enum edit rejected");
    Check(!draft.Set(Setting::MiddaySeconds, 1.5, error), "typed draft integer remains strict");
    Check(!draft.Set(Setting::SprintMaximum, std::numeric_limits<double>::quiet_NaN(), error), "draft rejects NaN");
    Check(!draft.Set(Setting::SprintMaximum, std::numeric_limits<double>::infinity(), error), "draft rejects infinity");
    Check(!draft.SetComment(Feature::Kick, std::string(513, 'x'), error), "oversized explanations rejected");
    Check(!draft.SetComment(Feature::Kick, std::string("x\0y", 3), error), "NUL explanatory text rejected");
    Require(draft.Set(Feature::CofSprint, true, error), "original StandAlone defaults can supply omitted optional values");
    auto target = old;
    Require(draft.Finish(target, error), "known original defaults make the typed sprint draft complete");
    Check(target->Number(Setting::SprintCostPerUnit)==.1&&!target->Number(Setting::SprintDrainPerSecond)&&
        !target->Number(Setting::SprintSpeed)&&!target->Number(Setting::WalkSpeed),
        "per-distance original fee is separate from legacy per-second and fixed speeds");
    for (const auto key : {Setting::SprintDrainPerSecond,Setting::SprintSpeed,Setting::WalkSpeed})
    {
        const auto published=target;
        Require(draft.Set(key,20,error),"old units may be retained while preparing migration");
        Check(!draft.Finish(target,error)&&target==published,"legacy CoF units reject activation without replacing the published snapshot");
        Require(draft.Set(key,std::nullopt,error),"explicitly clear the legacy unit");
        Require(draft.Finish(target,error),"activation becomes valid after clearing the legacy unit");
    }
    Require(draft.Set(Feature::CofSprint, false, error), "incomplete disabled feature can be retained");
    Require(draft.Finish(target, error), "valid restored draft publishes independently");
    Require(draft.Set(Setting::MiddaySeconds, 50, error), "cold edit changes known default");
    Require(draft.Set(Setting::MiddaySeconds, std::nullopt, error), "clearing known default restores declared default");
    Require(draft.Finish(target, error), "reset default draft publishes");
    Check(target->Integer(Setting::MiddaySeconds) == 180 &&
        Read(Serialize(*target))->Integer(Setting::MiddaySeconds) == 180, "default reset remains stable across reload");
    for (const auto& descriptor : Settings())
    {
        Draft ranges; Error rangeError;
        Check(ranges.Set(descriptor.id, descriptor.minimum, rangeError), "descriptor minimum is accepted by typed edit");
        Check(ranges.Set(descriptor.id, descriptor.maximum, rangeError), "descriptor maximum is accepted by typed edit");
        Check(!ranges.Set(descriptor.id, descriptor.minimum - 1, rangeError), "below descriptor minimum is rejected");
        Check(!ranges.Set(descriptor.id, descriptor.maximum + 1, rangeError), "above descriptor maximum is rejected");
    }
    Draft prose; const std::string maximumEscaping(512, '"');
    for (const auto& descriptor : Features()) Require(prose.SetComment(descriptor.id, maximumEscaping, error), "maximum feature explanation accepted");
    for (const auto& descriptor : Settings()) Require(prose.SetComment(descriptor.id, maximumEscaping, error), "maximum setting explanation accepted");
    Require(prose.Finish(target, error), "bounded complete comments snapshot publishes");
    const auto text = Serialize(*target);
    Check(text.size() <= MaximumBytes && Read(text)->Comment(Feature::Kick) == maximumEscaping,
        "worst-case escaping of every allowed explanation still fits parser byte cap and roundtrips");
}
void HotReads()
{
    const auto value = Read(Document());
    allocations = 0; observeAllocations = true;
    std::uint64_t sum{};
    for (unsigned i = 0; i < 100000; ++i)
    {
        sum += value->Enabled(Feature::Kick);
        sum += static_cast<std::uint64_t>(*value->Integer(Setting::MiddaySeconds));
        sum += value->Number(Setting::SprintMaximum).has_value();
        sum += value->Comment(Feature::Kick).size();
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
    observeAllocations = false;
    Check(sum > 0 && allocations == 0, "published fixed-array hot reads allocate nothing (not live performance acceptance)");
}
}
int main(int argc, char** argv)
{
    try
    {
        if (argc == 2 && std::string_view(argv[1]) == "--example")
        {
            Draft defaults; SnapshotPtr value; Error error;
            if (!defaults.Finish(value, error)) throw std::runtime_error(error.message);
            std::cout << Serialize(*value); return 0;
        }
        Defaults(); HordeSettings(); InputValidation(); RoundTrip(); FeatureRequirements(); DraftValidation(); HotReads(); GroupedVersion2(); BlindBoxPools(); CofStartWeights();
    }
    catch (const std::exception& error) { ++failures; std::cerr << "ERROR " << error.what() << '\n'; }
    std::cout << "checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
