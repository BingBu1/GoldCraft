// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/weapons/guest_cof_prediction.cpp"
#include <cstdio>

namespace csol::client
{
cl_enginefunc_t engine{};
cl_exportfuncs_t downstream{};
ref_params_t view{};
int activeId, animations, sounds, failures, checks;
cl_entity_t viewEntity{};
bool WeaponPresentationAllowed(int id) { return id == activeId; }
int ActiveWeaponHudId() { return activeId; }
bool HumanKickWeaponPresentationAllowed(int, int) { return true; }
void ReconcileWeaponAnimation(int, int, int, int, bool) { ++animations; }
bool PlayGuestCofLocalSound(const guest::cof::client::LocalSound&) noexcept { ++sounds; return true; }
void Check(bool value, int line)
{
    ++checks;
    if (!value) { ++failures; std::fprintf(stderr, "failure at %d\n", line); }
}
#define CHECK(x) Check((x), __LINE__)
local_state_t State(int id, int rounds, int flags = shot::Ready)
{
    ResetCofPrediction(); animations = sounds = 0; activeId = id;
    local_state_t s{};
    s.client.m_iId = id; s.client.viewmodel = 11; s.client.health = 100;
    auto& w = s.weapondata[ActiveWeaponSlot];
    w.m_iId = id; w.m_iClip = rounds; w.iuser1 = shot::BurstMarker; w.m_iWeaponState = flags;
    return s;
}
void Step(local_state_t& input, int buttons, unsigned seed, int run = 1)
{
    local_state_t result = input;
    usercmd_t cmd{}; cmd.buttons = buttons; cmd.msec = 10;
    CHECK(PredictGuestCof(&input, &result, &cmd, run, 1.0, seed));
    input = result;
}
void Ack(unsigned token, int sequence, bool v2 = true)
{
    unsigned char data[8] = { static_cast<unsigned char>(activeId & 255), static_cast<unsigned char>(activeId >> 8),
        static_cast<unsigned char>(sequence | (v2 ? shot::OrdinalBit : 0)) };
    std::memcpy(data + 4, &token, sizeof(token));
    CHECK(Confirm(nullptr, 8, data) == 1);
}
}
int main()
{
    using namespace csol::client;
    using csol::ActiveWeaponSlot;
    static cvar_t lw{}; lw.value = 1; localWeapons = &lw; view.health = 100;
    engine.GetViewModel = +[]() { return &viewEntity; };
    downstream.HUD_PostRunCmd = +[](local_state_t*,local_state_t*,usercmd_t*,int,double,unsigned){};
    for (int id : {899,902})
    for (bool aimed : {false,true})
    for (int rounds : {1,2,3,11})
    {
        auto s = State(id,rounds,shot::Ready | shot::Alternate | (aimed ? shot::Aimed : 0));
        const int seq = shot::Select(id,s.weapondata[ActiveWeaponSlot].m_iWeaponState,rounds,false,0).sequence;
        auto replay = s;
        Step(s, IN_ATTACK, 900);
        Step(replay, IN_ATTACK, 900, 0);
        CHECK(animations == 1);
        CHECK(s.weapondata[ActiveWeaponSlot].m_iClip == replay.weapondata[ActiveWeaponSlot].m_iClip);
        for (int cmd=1; cmd<=13; ++cmd) Step(s, 0, 900+cmd);
        const int shots = std::min(3, rounds);
        CHECK(animations == shots);
        CHECK(CofPredictedClip() == rounds - shots);
        CHECK(sounds == (id == 902 ? shots : 0));
        for (unsigned ordinal = 1; ordinal <= unsigned(shots); ++ordinal)
        {
            Ack(ordinal, seq);
            if (id == 902)
            {
                CHECK(ConsumeConfirmedCofSound(ShotSound(id)));
                CHECK(!ConsumeConfirmedCofSound(ShotSound(id)));
                Ack(ordinal, seq);
                CHECK(!ConsumeConfirmedCofSound(ShotSound(id)));
            }
        }
        CHECK(animations == shots);
    }
    auto held = State(902,35,shot::Ready | shot::Alternate);
    for (int i=0; i<76; ++i) Step(held,IN_ATTACK,i+1);
    CHECK(animations >= 6 && animations <= 7 && sounds == animations);
    CHECK(CofPredictedClip() == 35 - animations);
    auto noReload = State(902,8,shot::Ready | shot::Alternate);
    noReload.weapondata[ActiveWeaponSlot].m_fInReload = 1;
    Step(noReload, IN_ATTACK, 1);
    CHECK(animations == 0 && CofPredictedClip() == 8);
    auto autoMode = State(902,35);
    Step(autoMode,IN_ATTACK,1);
    for (int i=0;i<8;++i) Step(autoMode,IN_ATTACK,i+2);
    CHECK(animations==1);
    for(int i=0;i<5;++i) Step(autoMode,IN_ATTACK,10+i);
    CHECK(animations==2);
    auto s = State(902,35,shot::Ready|shot::Alternate);
    s.weapondata[ActiveWeaponSlot].m_fNextAimBonus=1023;
    Ack(0,9); Step(s,IN_ATTACK,9);
    CHECK(animations==1 && sounds==0 && s.weapondata[ActiveWeaponSlot].m_fNextAimBonus==0);
    auto disabled = State(902,35,shot::Ready|shot::Alternate);
    lw.value = 0; Step(disabled,IN_ATTACK,1); CHECK(animations==0 && CofPredictedClip()==-1);
    Ack(1,9); CHECK(animations==1 && !ConsumeConfirmedCofSound(ShotSound(902))); lw.value=1;
    auto legacy=State(902,35,shot::Ready|shot::Alternate);
    legacy.weapondata[ActiveWeaponSlot].iuser1=shot::Marker;
    Step(legacy,IN_ATTACK,99); Ack(99,9,false); Ack(99,9,false);
    CHECK(animations==2 && sounds==0);
    for (int id=896;id<=910;++id)
    {
        auto one=State(id,12);
        const auto a=shot::Select(id,shot::Ready,12,false,222);
        if(a.sequence<0)continue;
        Step(one,IN_ATTACK,222); Ack(1,a.sequence);
        CHECK(animations==1 && CofPredictedClip()==12-a.rounds);
        CHECK(one.weapondata[ActiveWeaponSlot].m_fNextAimBonus==1);
    }
    auto dry=State(902,0,shot::Ready|shot::Alternate); Step(dry,IN_ATTACK,5);CHECK(animations==0);
    auto wet=State(902,35);wet.client.waterlevel=3;Step(wet,IN_ATTACK,5);CHECK(animations==0);
    auto dead=State(902,35);dead.client.deadflag=1;Step(dead,IN_ATTACK,5);CHECK(animations==0);
    std::printf("{\"checks\":%d,\"failures\":%d}\n",checks,failures);
    return failures!=0;
}
