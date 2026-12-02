// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/weapons/original_gun_effects.hpp"
#define main StandalonePistolSdk
#include "balrog1_client_sdk.cpp"
#undef main
#include "wire_sample.hpp"
#include "../../native/csol/client/weapons/weapons.hpp"

// The test links the full production HUD_PostRunCmd dispatcher. UI owners
// outside the clock contract only observe presentation on first execution.
namespace csol::client {
bool HumanKickWeaponPresentationAllowed(int,int) { return true; }
void HumanKickPredictionFinished(int,int,bool) {}
std::uint64_t PendingWeaponAnimationSync(int) { return 0; }
bool ConsumeWeaponAnimationSync(std::uint64_t,int) { return false; }
}

namespace {
using namespace balrog_wire_test;
using namespace b1_fixture;
local_state_t Step(const local_state_t& snapshot,int buttons,unsigned msec,double renderTime)
{
    local_state_t from=snapshot, to{};
    usercmd_t cmd{};
    cmd.buttons=static_cast<short>(buttons);
    cmd.msec=static_cast<byte>(msec);
    WeaponPostRunCmd(&from,&to,&cmd,0,renderTime,123);
    Check(from.client.m_iId==to.client.m_iId && to.client.viewmodel==snapshot.client.viewmodel,
        "prediction preserves current weapon and view");
    return to;
}
void SwitchToStock(int id)
{
    Select(id);
    auto pistol = Step(State(id),IN_ATTACK,10,42.);
    auto ordinary = pistol;
    ordinary.client.m_iId = 28;
    ordinary.weapondata[0] = {};
    ordinary.weapondata[28].m_iId = 28;
    ordinary.weapondata[28].m_iClip = 30;
    Select(28);

    // The native prediction boundary copies the weapon slots. Simulate it
    // for a changed authoritative snapshot and for a carried prediction.
    const auto oldStock = downstream.HUD_PostRunCmd;
    downstream.HUD_PostRunCmd = [](local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned) {
        *to = *from;
    };
    const auto carried = Step(ordinary,0,10,43.);
    const weapon_data_t zero{};
    Check(!std::memcmp(&carried.weapondata[gun::clock::Slot],&zero,sizeof(zero)),
        "switch to a stock gun discards the old pistol anchor");
    Check(carried.weapondata[28].m_iClip==30,"stock weapon data preserved");
    ordinary.weapondata[gun::clock::Slot] = {};
    Check(!Step(ordinary,0,10,43.).weapondata[gun::clock::Slot].iuser1,
        "ordinary authoritative snapshot stays clear");
    ordinary.weapondata[gun::clock::Slot].m_iId = 31;
    ordinary.weapondata[gun::clock::Slot].iuser1 = id;
    ordinary.weapondata[gun::clock::Slot].fuser1 = 6.f;
    const auto foreign = Step(ordinary,0,10,43.);
    Check(!std::memcmp(&foreign.weapondata[gun::clock::Slot],&ordinary.weapondata[gun::clock::Slot],sizeof(zero)),
        "native-owned slot untouched");
    auto& foreignPistol = id == 191 ? b1Base : b1Blue;
    const auto savedName = foreignPistol.name;
    foreignPistol.name = "weapon_other";
    ordinary.weapondata[gun::clock::Slot] = pistol.weapondata[gun::clock::Slot];
    const auto otherServer = Step(ordinary,0,10,43.);
    Check(!std::memcmp(&otherServer.weapondata[gun::clock::Slot],&ordinary.weapondata[gun::clock::Slot],sizeof(zero)),
        "an unrelated server owns its custom fields");
    foreignPistol.name = savedName;
    downstream.HUD_PostRunCmd = oldStock;
}
void Test(const char* path)
{
    Setup();
    masteryPolicyReceived=true;
    masteryTiming={.85f,.7f,1.f/1.1f};
    SwitchToStock(191);
    SwitchToStock(244);
    unsigned pistols{}, skipped{}, shots{}, blocked{}, split{};
    std::ifstream input(path,std::ios::binary);
    if (!input) throw std::runtime_error("missing decoded stream");
    Sample s{};
    while (Read(input,s)) {
        if (s.id!=191 && s.id!=244) { ++skipped; continue; }
        if (s.phase==equip || s.phase==reconnect || s.phase==mapChange) module->reset();
        Select(s.id);
        local_state_t from{};
        from.client.m_iId=s.id; from.client.health=s.health; from.client.deadflag=s.deadflag;
        from.client.flags=s.playerFlags; from.client.viewmodel=s.viewmodel; from.client.fov=s.fov;
        from.client.iuser3=s.shootFlags; from.client.vuser4[1]=s.reserve; from.client.m_flNextAttack=s.nextAttack;
        from.weapondata[ActiveWeaponSlot]=s.weapon;
        from.weapondata[gun::clock::Slot]=s.commandClock;
        ++pistols;
        const auto out=Step(from,IN_ATTACK,17,42.);
        const auto& w=out.weapondata[ActiveWeaponSlot];
        Check(w.m_fReloadTime==259.f,"preserve tier three across command prediction");
        if (s.expectedCommandEnd<0.) {
            Check(!out.weapondata[gun::clock::Slot].iuser1 && w.m_iClip==s.clip,"no fire without a live matching recipient");
            ++blocked;
            continue;
        }
        const double end=s.expectedCommandEnd+double(float(.017));
        Check(gun::clock::Read(out.weapondata[gun::clock::Slot],s.id)==end,"first command uses authoritative end");
        const float when=static_cast<float>(end);
        const float expectedAccuracy=std::clamp(s.accuracy-.315f*(.375f-(when-s.lastFire)),.57f,.95f);
        Check(w.m_iClip==s.clip-1 && Accuracy(out)==expectedAccuracy,"first tap spends one and reproduces source precision");
        Check(balrog::UnpackAccuracy({w.fuser1,w.m_flNextReload})==when,"last fire in same epoch");
        const float delay=(s.weapon.m_iWeaponState&2) ? 2.5f : .22f;
        Check(Near(w.m_flNextPrimaryAttack,delay/1.1f-.017f),"tier three shot interval");
        const auto replay=Step(from,IN_ATTACK,17,100000.);
        Check(Accuracy(replay)==expectedAccuracy && replay.weapondata[0].m_iClip==w.m_iClip,"replay independent of client render clock");
        const auto reload=Step(from,IN_RELOAD,17,41.);
        Check(reload.weapondata[0].m_fInReload && Near(reload.client.m_flNextAttack,2.2f*.7f-.017f),
            "decoded mastery accelerates reload");
        ++shots;
        // Follow the retail split command path with no intervening snapshot.
        auto next=out;
        double oracle=end;
        for (auto ms : {25u,26u,27u}) {
            next=Step(next,0,ms,3.);
            oracle+=double(static_cast<float>(double(ms)*.001));
            Check(gun::clock::Read(next.weapondata[gun::clock::Slot],s.id)==oracle,"advance each replayed subcommand");
            ++split;
        }
    }
    Check(pistols==72 && skipped==72 && shots==48 && blocked==24 && split==144,"both time modes and both maps");
    std::cout<<"{\"frames\":"<<pistols<<",\"shots\":"<<shots<<",\"blocked\":"<<blocked
        <<",\"subcommands\":"<<split<<",\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";
}
}
int main(int argc,char** argv)
{
    if(argc!=2) return 2;
    try { Test(argv[1]); return b1_fixture::failures ? 1 : 0; }
    catch(const std::exception& error) { std::cerr<<error.what()<<'\n';return 2; }
}
