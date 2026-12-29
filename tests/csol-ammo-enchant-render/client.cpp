// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/scenario/core/enchant_cache.hpp"
#include "../../native/csol/client/scenario/core/enchant_glint.hpp"
#include "../../native/csol/client/weapons/mastery_prediction.hpp"
#include "../../native/csol/weapons/scenario_arms_prediction.hpp"
#include "../../native/csol/weapons/soulreaperex.hpp"
#include <cstdio>
#include <cstdlib>

namespace
{
namespace c = csol::client;
namespace w = csol::scenario::enchant;
namespace g = c::glint;
unsigned checks{};

void Check(bool ok, const char* test)
{
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", test); std::exit(1); }
    ++checks;
}

void Cache()
{
    c::EnchantCache local{};
    const auto send = [&](w::Packet packet)
    {
        w::Packet result;
        Check(w::Decode(w::Encode(packet).Data(), result), "wire decode");
        local.Apply(result);
    };
    const auto tip = [&](int value) { w::Packet p{w::Kind::Tip}; p.tip = value; send(p); };
    local.Observe(1, 0, 0, 100, 37, 28);
    w::Packet current{w::Kind::Self};
    current.player = 1;
    current.active = 1;
    current.viewmodel = 37;
    current.weaponmodel = 40;
    current.slots[0] = {21, 3, 0, 12, 31};
    current.slots[1] = {22, 4, 1};
    send(current);
    Check(!local.armed && !local.Equipped(), "disabled ignores updates");
    send({w::Kind::Reset, true, true});
    send(current);
    w::Packet h{w::Kind::Hud};
    h.player = 1;
    h.hud = {8, 0, 0, 28, .72f, .8f};
    send(h);
    Check(local.HudView().hud == h.hud && local.HudView().slot.xp == 12, "matched owner");
    current.slots[0].xp++;
    send(current);
    Check(local.HudView().hud == h.hud, "XP does not reset dynamic feedback");
    current.active = 2;
    current.viewmodel = 41;
    send(current);
    Check(!local.Equipped(), "stale native pose suppressed");
    local.Observe(1, 0, 0, 95, 41, 26);
    Check(local.HudView().active == 2 && local.HudView().hud == w::Hud{}, "reliable switch clears old HUD");
    send(h);
    Check(local.HudView().hud == w::Hud{}, "late HUD cannot leak across weapons");
    h.hud = {0, 100, w::BeamReady, 26};
    send(h);
    Check(local.HudView().hud == h.hud && local.players[1].chargedFor == 1, "charge pulse");
    local.Tick(.2f);
    send(h);
    Check(local.players[1].chargedFor == .5f, "repeated snapshots do not restart pulse");
    local.Observe(1, 0, 0, 0, 41, 26);
    Check(!local.HudView().active, "death hides the card");
    local.Observe(1, 0, 0, 100, 41, 26);
    Check(local.HudView().slot.id == 22, "respawn restores the card");
    current.player = 32;
    current.kind = w::Kind::Peer;
    send(current);
    local.Observe(1, 4, 32, 88, 41, 26);
    Check(local.armed == 0x80000001u && local.HudView().observing &&
        local.HudView().hud == w::Hud{}, "observer slot 32 independent");
    current.kind = w::Kind::Self;
    send(current);
    h.player = 32;
    send(h);
    Check(local.HudView().hud == h.hud, "observer full update");
    local.Observe(1, 3, 32, 88, 41, 26);
    Check(!local.Equipped(), "other observer cameras do not own the view");
    local.Observe(1, 0, 0, 88, 41, 26);
    current = {w::Kind::Peer}; current.player = 32;
    send(current);
    Check(local.armed == 1 && !local.players[32].Current().id, "disconnect");
    tip(w::Promotion); local.Tick(1); tip(w::Medical); tip(w::Awakening); tip(w::Core);
    auto view = local.HudView();
    Check(view.tip == w::Promotion && view.tipRemaining == 2 &&
        view.feedback == w::Medical && view.feedbackRemaining == 3, "critical tips survive treatment");
    local.Tick(2); tip(w::Blood);
    view = local.HudView();
    Check(view.tip == w::Awakening && view.tipRemaining == 3 && view.feedback == w::Blood, "feedback split");
    local.Tick(3);
    Check(local.HudView().tip == w::Core && !local.HudView().feedback, "queued core");
    local.Tick(3);
    Check(!local.HudView().tip && !local.queued, "tip queue expires");
    send({w::Kind::Reset, true, false});
    Check(!local.glint && !local.armed && !local.HudView().active && !local.HudView().tip, "replay");
    send({w::Kind::Reset, false, true});
    Check(!local.enabled && !local.glint, "disabled wins over glint flag");
}

void FibreField()
{
    Check(g::Arm("models/guest/cof/browning/v_browning.mdl", "TEST.bmp") &&
        !g::Arm("models/v_ak47.mdl", "test.bmp"), "Browning ref_armsleeve exact owner");
    for (const char* name : {"view_finger.bmp", "VIEW_GLOVE.BMP", "#256256hand.BMP", "fingers.bmp",
            "hand.bmp", "glove.bmp", "sleeve.bmp", "#512512cso_girl_hand_long.bmp"})
        Check(g::Arm("models/v_any.mdl", name), "arm material");
    Check(!g::Arm("models/v_ak47.mdl", "forearm.bmp") &&
        g::Effect("map_fullbright.bmp") && g::Effect("Reticle.bmp") &&
        g::Effect("$0b_beamgun_effect_v.bmp"), "handguard and FX separation");
    g::Pixels pixels{};
    g::Fibres(pixels);
    const auto [lo, hi] = std::minmax_element(pixels.begin(), pixels.end());
    Check(*lo < 10 && *hi >= 224, "mask has both ridges and troughs");
    float full[5][4]{}, low[5][4]{};
    g::Prepare(full, {8, 1}, {}, w::DefaultStyle(8), 0, 0, 0);
    g::Prepare(low, {8, 1}, {0, 75}, w::DefaultStyle(8), 0, 0, 0);
    Check(std::abs(low[0][3] / full[0][3] - 1.315f) < 1e-6f, "Pact uses server missing health percentage");
    for (int id = 1; id <= w::Count; ++id)
    {
        for (int tier = 1; tier <= 5; ++tier)
        {
            w::Slot s{id, std::min(4, tier), std::max(0, tier - 3)};
            float p[5][4]{};
            auto style = w::DefaultStyle(id);
            g::Prepare(p, s, {}, style, 0, 0, 0);
            Check((tier == 1) == (p[3][2] == 0 && p[3][3] == 0), "crossed field starts at level 2");
            Check((tier >= 3) == (p[2][3] > 0), "pulse starts at level 3");
            for (int k = 0; k < 3; ++k)
            {
                const float a = ((style.primary >> (16 - 8 * k)) & 255) / 255.f;
                const float b = ((style.secondary >> (16 - 8 * k)) & 255) / 255.f;
                if (id == 23 && tier >= 4) continue;
                Check(p[1][k] == a && p[2][k] == (tier < 3 ? a : tier == 3 ? .75f * a + .25f : b),
                    "level colours");
            }
        }
    }
}

struct Snapshot
{
    struct Client
    {
        int m_iId{28}, deadflag{}, weaponanim{};
        float health{100}, m_flNextAttack{}, vuser4[3]{}, fov{};
    } client;
    weapon_data_t weapondata[32]{};
};

void Prediction()
{
    namespace arms = csol::scenario_arms;
    struct Command { int msec{20}, buttons{IN_ATTACK}; } cmd;
    Snapshot from;
    auto& before = from.weapondata[28];
    before.m_iId = 28;
    before.m_fInReload = 1;
    c::enchantPrediction = {28, .7f, .5f, true};
    auto to = from;
    {
        c::StockPactReload scope(from, to, true);
        Check(from.client.vuser4[1] == 30, "native predictor can finish AK reload with zero reserve");
        to.client.vuser4[1] = 0;
        auto& after = to.weapondata[28];
        after.m_iClip = 29;
        after.m_fInReload = 0;
        after.m_flNextPrimaryAttack = .08f;
        c::ApplyStockMasteryPrediction(from, to, cmd);
        Check(std::abs(after.m_flNextPrimaryAttack - .05f) < .00001f, "transfer and fire with no mastery");
    }
    Check(!from.client.vuser4[1] && !to.client.vuser4[1], "native pact never leaks reserve");
    c::masteryPolicyReceived = true;
    c::masteryTiming = {.8f, .5f, .4f};
    before.m_fReloadTime = csol::scenario::custom::MasteryTierField(3);
    Check(c::MasteryShotTime(before, 3) == 1 && c::MasteryReloadTime(before, 3) == 1, "shared cap");
    before.m_iId = 26;
    Check(c::MasteryShotTime(before, 1) == .4f, "unrelated weapon keeps mastery");
    c::enchantPrediction = {};
    c::ResetMasteryPrediction();
    for (const bool free : {false, true})
    for (int count : {0, 1, 40, 90})
    {
        float reserve = float(count);
        c::PredictedMagazine m{reserve, free};
        Check(m.Available() == (free || count), "pact availability");
        int clip = 4;
        m.Load(clip, 35);
        Check(clip == (free ? 35 : std::min(35, 4 + count)) &&
            reserve == float(free ? count : std::max(0, count - 31)), "magazine transfer");
        for (const auto& arm : arms::Weapons)
        {
            Snapshot::Client owner;
            owner.vuser4[1] = float(count);
            weapon_data_t data{};
            data.m_iId = arm.id;
            data.m_flNextPrimaryAttack = -.01f;
            data.iuser1 = 3;
            arms::Simulate(arm, data, owner, {false, false, true, true}, {}, .1f, 1, 3, free);
            Check(bool(data.m_fInReload) == (free || count), "manual reload");
            owner.m_flNextAttack = 0;
            arms::Simulate(arm, data, owner, {false, arm.id == arms::Svd, false, true}, {}, .1f, 1, 3, free);
            Check(data.m_iClip == (free ? arm.clip : std::min(arm.clip, count)) &&
                owner.vuser4[1] == float(free ? count : std::max(0, count - arm.clip)), "CSOL free full magazine");
            Check(data.iuser1 == (arm.id == arms::Svd ? 2 : 3), "SVD grenade remains independent");
        }
    }
}
}

int main()
{
    Cache();
    FibreField();
    Prediction();
    std::printf("PASS %u client state, fibre field and prediction checks\n", checks);
}
