// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/scenario/custom/road_supply.hpp"
#include "../../native/csol/weapons/scenario_arms_prediction.hpp"
#include <cassert>
#include <cstdio>
#include <limits>

using namespace csol::scenario::supply;
namespace arms = csol::scenario_arms;
namespace
{
struct WeaponData
{
    int m_iClip{}, m_iWeaponState{}, m_fInZoom{}, m_fInReload{}, iuser1{};
    float m_flNextPrimaryAttack{}, m_flNextSecondaryAttack{}, m_flTimeWeaponIdle{};
    float fuser1{}, fuser2{}, fuser3{}, m_flNextReload{}, m_flPumpTime{}, m_fNextAimBonus{};
};
struct PlayerData { float m_flNextAttack{}, vuser4[3]{}, fov{90}; };

void CheckWaterGun()
{
    using namespace arms;
    constexpr auto gun = *Find(WaterGun);
    static_assert(gun.id == 68 && gun.clip == 40 && gun.reserve == 120 && gun.speed == 250);
    static_assert(gun.cycle == .067f && gun.reload == 2.7f && gun.penetration == 1 && gun.rangeModifier == .8f);
    static_assert(gun.normalDamage == 23 && gun.zombieDamage == 60 && gun.scenarioDamage == 70);
    static_assert(Ballistics(gun).power == 21 && Ballistics(gun).distance == 800 && Ballistics(gun).effects == 2);
    static_assert(!HasSecondary(WaterGun) && !HasSecondary(DualMP7) && HasSecondary(AK) && HasSecondary(Svd));
    static_assert(Recoil(WaterGun,{false,false,120}).change == 6);
    static_assert(Recoil(WaterGun,{true,true,120}).pitch == .5f);
    static_assert(Recoil(WaterGun,{true,true,0}).pitch == .2f);
    static_assert(Recoil(WaterGun,{true,false,0}).pitch == .225f);
    static_assert(Spread(WaterGun,1.f,{false,false,0},false) == .2f);
    static_assert(Spread(WaterGun,1.f,{false,false,0},true) == .03f);
    static_assert(FireIdle(WaterGun) == 2 && Idle(WaterGun) == 20 && DrawTime(WaterGun) == .75f);
    static_assert(Accuracy(WaterGun,0) == 0 && Accuracy(WaterGun,8) < .8f && Accuracy(WaterGun,9) == .8f);
    WeaponData w{};
    PlayerData p{};
    p.vuser4[1] = 600;
    w.m_iClip = 40;
    const auto step = [&](Buttons buttons, int anim = 3) {
        return Simulate(gun,w,p,buttons,{false,false,0},gun.cycle,gun.reload,anim);
    };
    assert(!step({false,true,false,true}).fire && p.fov == 90 && w.m_iClip == 40);
    assert(!step({true,false,false,false}).fire);
    for (int i=0; i<40; ++i)
    {
        const float previous = i == 0 ? 0 : std::min(.8f,float(i*i)/230.f+.45f);
        const auto shot = step({true,true,false,true},3+i%3);
        assert(shot.fire && !shot.grenade && shot.animation == 3+i%3 && shot.spread == previous*.03f);
        assert(w.m_iClip == 39-i && w.m_fInZoom == i+1);
        Advance(w,p.m_flNextAttack,66);
        assert(!step({true,false,false,true}).fire);
        Advance(w,p.m_flNextAttack,2);
    }
    assert(step({true,false,false,true}).empty && w.m_flNextPrimaryAttack == .2f);
    Advance(w,p.m_flNextAttack,201);
    p.fov = 80;
    const auto reload = step({false,false,true,true});
    assert(w.m_fInReload && reload.animation == 1 && p.m_flNextAttack == 2.7f);
    assert(!w.m_fInZoom && w.fuser1 == 0 && p.fov == 80);
    assert(!step({true,false,false,true}).fire && w.m_iClip == 0 && p.vuser4[1] == 600);
    p.m_flNextAttack = 0;
    assert(!step({}).fire && w.m_iClip == 40 && p.vuser4[1] == 560);
    for (int i=1;i<=100;++i) assert(Starter(i) != WaterGun);
}

void CheckGuns()
{
    using namespace arms;
    constexpr auto gun = *Find(Svd);
    static_assert(gun.clip == 45 && gun.reserve == 90);
    static_assert(BlastRadius == 196 && SvdGrenadeDamage == 5800);
    static_assert(Spread(Svd, 0, {false,false,180}, true) == .007f);
    static_assert(Spread(Svd, 0, {false,false,180}, false) == .8f);
    static_assert(Spread(Svd, 0, {true,true,0}, false) == .003f);
    static_assert(Accuracy(AK, 6) == 1 && Accuracy(DualMP7, 14) == 1.5f);
    assert(BlastDamage(5800, 0, false) == 5800 && BlastDamage(5800, 0, true) == 116);
    assert(std::abs(BlastDamage(5800, 98, false) - 2900) < .001f);
    assert(BlastDamage(5800, 196, false) == 0 && BlastDamage(5800, 250, false) == 0);
    int reserve = 60;
    assert(!ConsumeGrenade(reserve, false) && reserve == 60);
    for (int bad : {-1, 0, 61, 1000}) assert(!ConsumeGrenade(bad, true));
    WeaponData w{};
    PlayerData player{};
    w.m_iClip = gun.clip;
    w.iuser1 = 60;
    player.vuser4[1] = 90;
    constexpr Motion motion{true,false,0};
    constexpr Buttons held{false,true,false,true};
    const auto step = [&](Buttons buttons) {
        return Simulate(gun, w, player, buttons, motion, gun.cycle, gun.reload, 3);
    };
    assert(!step({false,true,false,false}).grenade && w.iuser1 == 60);
    player.m_flNextAttack = .5f;
    assert(!step(held).grenade && w.iuser1 == 60);
    player.m_flNextAttack = 0;
    const auto base = w;
    assert(step(held).grenade && w.iuser1 == 59 && w.m_iClip == 45);
    w = base;
    assert(step(held).grenade && w.iuser1 == 59);
    for (int remain = 58; remain >= 0; --remain)
    {
        assert(w.m_flNextSecondaryAttack == .3f);
        Advance(w, player.m_flNextAttack, 200);
        Advance(w, player.m_flNextAttack, 99);
        assert(!step(held).grenade);
        Advance(w, player.m_flNextAttack, 2);
        const auto action = step(held);
        assert(action.grenade && !action.fire && action.animation == 6);
        assert(w.iuser1 == remain && w.m_iClip == 45 && player.vuser4[1] == 90);
    }
    Advance(w, player.m_flNextAttack, 301);
    assert(step(held).empty && w.iuser1 == 0 && w.m_iClip == 45);
    for (int i = 0; i < gun.clip; ++i)
    {
        const auto action = step({true,false,false,true});
        assert(action.fire && action.animation == 1 && w.m_flNextPrimaryAttack == AkCycle);
        assert(w.iuser1 == 0 && w.m_iClip == 44-i);
        Advance(w, player.m_flNextAttack, 96);
    }
    assert(step({false,false,true,true}).animation == 2 && w.m_fInReload);
    assert(!step(held).grenade && w.iuser1 == 0);
    player.m_flNextAttack = 0;
    step({});
    assert(w.iuser1 == 0 && w.m_iClip == 45 && player.vuser4[1] == 45);
    w.iuser1 = 17;
    w.m_iClip = 12;
    w.m_flNextPrimaryAttack = -.001f;
    step({false,false,true,true});
    assert(w.m_fInReload);
    player.m_flNextAttack = 0;
    step({});
    assert(w.iuser1 == 17 && w.m_iClip == 45 && player.vuser4[1] == 12);
    w.m_iClip = 0;
    player.vuser4[1] = 0;
    assert(step(held).grenade && w.iuser1 == 16 && w.m_iClip == 0);
    w = {};
    w.m_iClip = 80;
    w.m_iWeaponState = Left;
    for (int i = 0; i < 80; ++i)
    {
        const auto result = Simulate(*Find(DualMP7), w, player, {true,true,false,true}, motion, .07f, 3.6f, 4);
        assert(result.fire && result.left == (i % 2 == 0));
        assert(result.animation == (i % 2 ? 8 : 2) + (i >= 78 ? 5 : 0));
        Advance(w, player.m_flNextAttack, 71);
    }
    assert(!w.m_iClip);
    w = {};
    w.m_iClip = 60;
    Simulate(*Find(AK), w, player, held, motion, AkCycle, 2.45f, 3);
    assert(player.fov == 55 && w.m_iClip == 60);
    Advance(w, player.m_flNextAttack, 301);
    Simulate(*Find(AK), w, player, held, motion, AkCycle, 2.45f, 3);
    assert(player.fov == 90 && w.m_iClip == 60);

    // A wire-truncated half millisecond cannot turn a held click into two attacks.
    for (int i = 0; i < 96; ++i)
    {
        w = {};
        w.m_iWeaponState = Paired;
        const float original = AkCycle - csol::machineguns::StepSeconds(i);
        w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = std::trunc(original*1000.f)/1000.f;
        csol::machineguns::PackAttackClock(w, original, 0);
        w.m_flPumpTime = std::trunc(w.m_flPumpTime*1000.f)/1000.f;
        w.m_fNextAimBonus = std::trunc(w.m_fNextAimBonus*1000.f)/1000.f;
        UnpackClock(w, player.m_flNextAttack);
        assert(w.m_flNextPrimaryAttack == original && w.m_flNextSecondaryAttack == original);
    }
    std::puts("PASS SVD EX 60 launches, last shell, empty, 45 shots, reload, replay, paired clocks and blast falloff");
    std::puts("PASS dual MP7 80 alternating shots and last-shot animations, AK zoom and 96 clock boundaries");
}
}

int main()
{
    CheckGuns();
    CheckWaterGun();
    int ak{}, dual{}, svd{};
    for (int roll = 1; roll <= 100; ++roll)
    {
        const int id = arms::Starter(roll);
        assert(arms::Find(id));
        ak += id == arms::AK;
        dual += id == arms::DualMP7;
        svd += id == arms::Svd;
    }
    assert(ak == 45 && dual == 45 && svd == 10 && !arms::Starter(0) && !arms::Starter(101));
    static_assert(arms::Find(arms::AK)->cycle == arms::Find(arms::Svd)->cycle);
    static_assert(arms::AkCycle == .0955f && arms::SvdGrenadeCycle == .3f && arms::SvdGrenadeCapacity == 60);
    for (int mask = 0; mask < 16; ++mask)
    {
        Choices choices;
        for (int i = 0; i < 4; ++i) choices.Offer(static_cast<Reward>(i), mask & (1 << i));
        assert(choices.Pick(0) == Reward::None && choices.Pick(choices.count + 1) == Reward::None);
        int seen{};
        for (int i = 1; i <= choices.count; ++i)
        {
            const int bit = 1 << static_cast<int>(choices.Pick(i));
            assert(!(seen & bit));
            seen |= bit;
        }
        assert(seen == mask);
    }
    for (int size = 0; size <= 32; ++size)
        for (int hero = -1; hero < size; ++hero)
        {
            std::array<int, 32> ids{}, hits{};
            if (hero >= 0) ids[hero] = arms::Svd;
            const WeaponDraw draw(ids.data(), size, arms::Svd);
            assert(draw.Index(-1) == -1 && draw.Index(draw.Tickets()) == -1);
            for (int ticket = 0; ticket < draw.Tickets(); ++ticket)
            {
                const int i = draw.Index(ticket);
                assert(i >= 0 && i < size);
                ++hits[i];
            }
            for (int i = 0; i < size; ++i)
                if (hero < 0 || size == 1) assert(hits[i] == 1);
                else if (i == hero) assert(100 * hits[i] == 5 * draw.Tickets());
                else assert(hits[i] * (size - 1) * 100 == 95 * draw.Tickets());
        }
    std::puts("PASS eligible pools 0..32, 5% hero and uniform ordinary draws, singleton and invalid tickets");
    Clock timer;
    assert(!timer.Begin(7, false) && !timer.Due(100));
    assert(!timer.Begin(7, true) && timer.Due(100));
    timer.Blocked(100);
    assert(!timer.Due(100.99f) && timer.Due(101));
    static_assert(MinInterval == 45 && MaxInterval == 80);
    for (int gap = MinInterval; gap <= MaxInterval; ++gap)
    {
        timer.Schedule(200, gap);
        assert(!timer.Begin(7, true) && !timer.Due(200 + gap - .01f) && timer.Due(200 + gap));
    }
    assert(timer.Begin(8, true) && timer.Due(240));
    assert(timer.Begin(8, false) && !timer.Due(1000));
    assert(!timer.Begin(8, true) && timer.Due(1001));
    struct World
    {
        int failure{};
        bool Clear(Point start, Point end)
        {
            if (failure == 6 && start == end && end[0] >= 190) return false;
            if (failure == 7 && start[1] < -6 && end[1] > 0) return false;
            if (failure == 8 && start[0] == end[0] && start[2] < end[2]) return false;
            if (failure == 9 && start[0] == end[0] && start[2] > end[2]) return false;
            return failure != 1 || !(start[0] <= 90 && end[0] >= 90);
        }
        bool Support(Point& pt, float)
        {
            if (failure == 2 && pt[0] > 70 && pt[0] < 120) return false;
            if (failure == 3 && pt[1] < -20) return false;
            if (failure == 10 && pt[0] == 0) return false;
            if (failure == 11 && pt[0] > 90) { pt[2] = std::numeric_limits<float>::quiet_NaN(); return true; }
            const float height = failure == 4 ? 18.125f : (failure == 8 || failure == 14) ? 18.f : failure == 9 ? -18.f : 0.f;
            pt[2] = pt[0] > 70 ? height : 0.f;
            return true;
        }
        bool SolidBelow(Point first, Point last)
        {
            if (failure == 12 && first[0] < 73 && last[0] > 73) return false;
            if (failure == 13 && first[1] == 0 && last[1] < -20) return false;
            if (failure == 14 && first[2] != last[2]) return false;
            return true;
        }
        bool Visible(Point) { return failure != 5; }
    } world;
    Point floor{};
    assert(Road(world, {0,0,36}, 197, 0, floor) && floor[0] == 197 && floor[2] == 0);
    assert(!Road(world, {0,0,58}, 200, 0, floor));
    assert(!Road(world, {0,std::numeric_limits<float>::quiet_NaN(),36}, 200, 0, floor));
    assert(!Road(world, {0,0,36}, std::numeric_limits<float>::infinity(), 0, floor));
    assert(Road(world, {0,0,36}, -100, -100, floor) && floor[0] == -100 && floor[1] == -100);
    for (world.failure = 1; world.failure <= 14; ++world.failure)
        assert(!Road(world, {0,0,36}, 200, 0, floor));
    for (const auto [width,height] : {MarkerLayout::Pixel{320,200}, {640,480}, {1920,1080}, {3840,2160}})
    {
        const int scale = std::clamp(height / 540, 1, 3);
        const int inset = scale * 26 + 14;
        for (int x : {-1, inset, width / 2, width - inset, width + 1})
            for (int y : {-1, inset, height / 2, height - inset, height + 1})
            {
                MarkerLayout layout;
                for (std::size_t i = 0; i < Limit; ++i)
                {
                    const auto point = layout.Place({x,y},width,height,scale,inset);
                    assert(point[0] >= inset && point[0] <= width - inset);
                    assert(point[1] >= inset && point[1] <= height - inset);
                    for (std::size_t k = 0; k < i; ++k)
                        assert(std::abs(point[0] - layout.occupied[k][0]) >= std::max(44,scale * 34) ||
                            std::abs(point[1] - layout.occupied[k][1]) >= scale * 26 + 16);
                }
            }
    }
    std::puts("PASS 100 coincident marker groups, center, corners, edge clamps at four resolutions");
    Snapshot markers;
    static_assert(Limit == 7);
    unsigned char packet[97]{1, 8,0,0,0, 0xf8,0xff,0xff,0xff, 0x40,0x9c,0,0};
    assert(markers.Read(packet, 13) && markers.count == 1);
    assert(markers.boxes[0][0] == 1 && markers.boxes[0][1] == -1 && markers.boxes[0][2] == 5000);
    for (int i = 0; i < 37; ++i) if (i != 13) assert(!markers.Read(packet, i));
    packet[0] = 4;
    assert(!markers.Read(packet, 37) && markers.count == 1);
    packet[0] = 3;
    assert(markers.Read(packet, 37) && markers.count == 3);
    for (int count = 4; count <= 7; ++count)
    {
        packet[0] = static_cast<unsigned char>(count);
        assert(markers.Read(packet, 1 + 12*count) && markers.count == count);
    }
    for (int size = 0; size < 85; ++size) assert(!markers.Read(packet, size) && markers.count == 7);
    packet[0] = 8;
    assert(!markers.Read(packet, 97) && markers.count == 7);
    packet[0] = 0;
    assert(markers.Read(packet, 1) && markers.count == 0);
    std::puts("PASS walkable corridor, wall, gap, unsupported corner, tall step, occlusion and marker snapshots");
    std::puts("PASS 100 opening rolls, 16 eligibility masks, 36 intervals (45..80s), blocked/paused/round transitions");
}
