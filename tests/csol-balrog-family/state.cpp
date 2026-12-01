// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/balrog_state.hpp"
#include <bit>
#include <cstdio>

int main(int argc, char** argv)
{
    using namespace csol::balrog;
    unsigned checks{}, failures{};
    const auto check = [&](bool value, const char* label) {
        ++checks;
        if (!value) { ++failures; std::printf("FAIL %s\n", label); }
    };
    // Expected values are captured from the original MP instructions, not
    // calculated by a second implementation of the port. SHA39f962f3,
    // analysis/balrog-family-20261130/replay_state.py and state-replay.json.
    struct PistolCase { int shots; float last, accuracy, now; int next; unsigned result, lastBits; };
    constexpr PistolCase pistolCases[]{
        {0,0,.95f,1,1,0x3f733333,0x3f800000},
        {0,1,.95f,1.22f,1,0x3f66b368,0x3f9c28f6},
        {0,1,.95f,3,1,0x3f733333,0x40400000},
        {0,1,.58f,1.01f,1,0x3f11eb85,0x3f8147ae},
        {1,1,.95f,1.22f,2,0x3f733333,0x3f800000},
        {-1,1,.95f,1.22f,0,0x3f66b368,0x3f9c28f6},
    };
    for (const auto& c : pistolCases)
    {
        Balrog1State state{c.shots,c.last,c.accuracy};
        const bool accepted=state.BeginTrigger(c.now);
        check(accepted==(c.next<=1) && state.shots==c.next &&
            std::bit_cast<unsigned>(state.accuracy)==c.result &&
            std::bit_cast<unsigned>(state.lastFire)==c.lastBits,
            "Balrog1 trigger and recovery match original x86 float bits");
    }
    struct CubeCase { int shots; unsigned rifle, machinegun; };
    constexpr CubeCase cubeCases[]{
        {0,0x3ec9e7f5,0x3e9c4b74}, {1,0x3ed97d1b,0x3eaf286c},
        {4,0x3f6ef86e,0x3f666666}, {10,0x3fc00000,0x3f666666},
        {30,0x3fc00000,0x3f666666}, {0x7fffffff,0x3ec7ae14,0x3e99999a},
    };
    for (const auto& c : cubeCases)
    {
        const auto next=NextShot(c.shots);
        check(std::bit_cast<unsigned>(ShotAccuracy<3>(next,230.f,.39f,1.5f))==c.rifle &&
            std::bit_cast<unsigned>(ShotAccuracy<3>(next,190.f,.3f,.9f))==c.machinegun,
            "Balrog5/7 cubic accuracy matches original x87 and signed wrap");
    }
    struct BcsCase { int shots, clip, reserve, next; bool bcs, fire; unsigned accuracy; };
    constexpr BcsCase bcsCases[]{
        {0,30,120,1,false,true,0x3ecf2050},
        {14,15,120,15,false,true,0x3f400000},
        {15,15,120,16,true,true,0x3f333333},
        {16,15,120,17,true,true,0x3f333333},
        {15,15,0,16,false,true,0x3f400000},
        {15,0,120,0,false,false,0},
        {0,0,0,0,false,false,0},
        {0x7fffffff,30,120,(-2147483647-1),false,true,0x3ecccccd},
        {-1,30,120,0,false,true,0x3ecccccd},
    };
    for (const auto& c : bcsCases)
    {
        Balrog3State state{c.shots};
        const auto result = state.BeginTrigger(c.clip,c.reserve);
        check(state.shots==c.next && state.bcs==c.bcs && result.bcs==c.bcs && result.fire==c.fire,
            "Balrog3 trigger state matches original instruction replay");
        if (result.fire)
        {
            check(std::bit_cast<unsigned>(result.accuracy)==c.accuracy,
                "Balrog3 original accuracy float bits");
            int clip=c.clip,reserve=c.reserve;
            state.Consume(clip,reserve);
            check(clip==c.clip-(c.bcs?0:1) && reserve==c.reserve-(c.bcs?1:0),
                "Balrog3 uses only the selected ammo store");
        }
    }
    struct SpreadCase { bool bcs, fieldGreater, byteFlag, playerFlag200; unsigned expected; };
    constexpr SpreadCase spreadCases[]{
        {false,true,false,false,0x3dcccccd}, // SpreadJump * .5
        {false,true,true,true,0x3dcccccd},
        {false,false,true,false,0x3ca3d70a}, // SpreadStand * .5
        {false,false,false,true,0x3ca3d70a},
        {false,false,false,false,0x3dcccccd},
        {true,true,false,false,0x3deb851f}, // BCS_SpreadJump * .5
        {true,false,true,false,0x3ccccccd}, // BCS_SpreadStand * .5
        {true,false,false,true,0x3ccccccd},
        {true,false,false,false,0x3deb851f},
    };
    for (const auto& c : spreadCases)
    {
        const float spread=Balrog3PrimarySpread(Balrog3Base,c.bcs,.5f,
            c.fieldGreater,c.byteFlag,c.playerFlag200);
        check(std::bit_cast<unsigned>(spread)==c.expected,
            "Balrog3 original Jump/Stand spread branch matches IDA conditions");
    }
    // Captured by replay_balrog3_tempemit.py from the exact original caller
    // and message writer. No renderer or projectile behavior is inferred.
    struct EmissionCase
    {
        std::uint16_t weaponId;
        std::array<float,3> traceEnd;
        std::array<unsigned,3> originBits;
        bool blue;
    };
    constexpr EmissionCase emissionCases[]{
        {195,{11.25f,-22.5f,33.75f},{0x41340000,0xc1b40000,0x42670000},false},
        {245,{-180.125f,2047.875f,-24.f},{0xc3342000,0x44fffc00,0},true},
        {674,{0.f,0.f,200.f},{0,0,0x43600000},false},
    };
    for (const auto& c : emissionCases)
    {
        const auto emission=Balrog3ImpactEmission(c.weaponId,c.traceEnd);
        check(emission.sprite==(c.blue?"sprites/balrog5stack_blue.spr":"sprites/balrog5stack.spr"),
            "Balrog3 BCS sprite follows original weapon ID rather than target or catalog ID");
        for(std::size_t axis=0;axis<c.originBits.size();++axis)
            check(std::bit_cast<unsigned>(emission.origin[axis])==c.originBits[axis],
                "Balrog3 BCS origin matches the original trace-end plus 24 instruction replay");
    }
    check(Balrog3ImpactEmission(686,{}).sprite=="sprites/balrog5stack.spr",
        "catalog item 686 must not be mistaken for original weapon ID 245");
    Balrog3State transition{15,false};
    const auto entering=transition.BeginTrigger(15,1);
    check(entering.bcs && entering.cycleTime==.075f,"BCS entry keeps the previous normal shot clock");
    int transitionClip=15,transitionReserve=1;
    transition.Consume(transitionClip,transitionReserve);
    const auto leaving=transition.BeginTrigger(transitionClip,transitionReserve);
    check(!leaving.bcs && leaving.cycleTime==.055f,"BCS exit keeps the previous BCS shot clock");
    struct StackCase { unsigned target, token, hits, level, nextTarget, nextHits, nextLevel; };
    constexpr StackCase stackCases[]{
        {0,1,0,0,1,0,0}, {1,1,0,0,1,1,0}, {1,1,2,0,1,0,1},
        {1,1,2,4,1,0,5}, {1,1,0,5,1,0,5}, {1,2,2,5,2,0,0},
        {1,2,0,0,2,0,0}, {1,1,1,3,1,2,3},
    };
    for (const auto& c : stackCases)
    {
        Balrog5Stack state{c.target,static_cast<std::uint16_t>(c.hits),static_cast<std::uint16_t>(c.level)};
        const bool full=state.Hit(c.token);
        check(state.target==c.nextTarget && state.hits==c.nextHits && state.level==c.nextLevel &&
            full==(c.nextLevel==5),"Balrog5 target stack matches original instruction replay");
    }
    Balrog5Stack serialReuse{0x100000001ull,2,5};
    check(!serialReuse.Hit(0x200000001ull) && !serialReuse.hits && !serialReuse.level,
        "edict reuse cannot inherit a previous entity's stack");

    struct ChargeCase { int shots, threshold; bool armed; int nextShots, nextThreshold; bool nextArmed; };
    constexpr ChargeCase chargeCases[]{
        {0,7,false,1,7,false}, {6,7,false,0,9,true}, {0,9,true,1,9,false},
        {10,11,false,0,9,true}, {5,7,false,6,7,false},
    };
    for (const auto& c : chargeCases)
    {
        Balrog7Charge state{c.shots,c.threshold,c.armed};
        if (state.ShotCompleted()) state.threshold=9; // original RandomLong test adapter
        check(state.shots==c.nextShots && state.threshold==c.nextThreshold && state.armed==c.nextArmed,
            "Balrog7 next-shot arming matches original instruction replay");
        state.Reset(11);
        check(!state.shots && !state.armed && state.threshold==11,
            "Balrog7 idle/deploy reset clears the pending explosion");
    }
    check(Balrog3DamageMode(-1)==DamageMode::Normal &&
        Balrog3DamageMode(64)==DamageMode::Normal &&
        Balrog3DamageMode(256)==DamageMode::Normal,
        "unknown service modes do not enter a weapon damage family");
    check(!Balrog3AllowsSameTeam(-1,false) &&
        Balrog3AllowsSameTeam(-1,true),
        "shared same-team override remains independent from mode validity");

    check(Balrog3DamageMode(15)==DamageMode::Scenario &&
        Balrog3DamageMode(17)==DamageMode::Scenario &&
        Balrog3DamageMode(48)==DamageMode::Scenario &&
        Balrog3DamageMode(59)==DamageMode::Scenario,
        "scenario property selection precedes the zombie family");
    check(Balrog3DamageMode(30)==DamageMode::Zombie &&
        Balrog3DamageMode(57)==DamageMode::Zombie &&
        Balrog3DamageMode(42)==DamageMode::Normal,
        "original zombie predicate includes its two trailing cases");
    check(Balrog3BcsTarget(false,0,2,0) &&
        !Balrog3BcsTarget(true,2,1,17) &&
        Balrog3BcsTarget(true,1,0,17),
        "player EAX truth and same-team AL equality are independent");

    // Optional private oracle is generated by replay_b3.py from SHA-pinned
    // original MP/client/HW instructions. It contains no game bytes.
    if (argc > 1)
    {
        std::FILE* input = std::fopen(argv[1], "r");
        check(input != nullptr, "original instruction oracle fixture opens");
        unsigned rows{}, modes{}, targets{}, teamRules{}, spreads{};
        char kind{};
        while (input && std::fscanf(input, " %c", &kind)==1)
        {
            ++rows;
            if (kind=='M')
            {
                int mode{}, expected{};
                if (std::fscanf(input,"%d %d",&mode,&expected)!=2)
                { check(false,"complete mode oracle row"); break; }
                check(static_cast<int>(Balrog3DamageMode(mode))==expected,
                    "service mode matches original MP property-pair selection");
                ++modes;
            }
            else if (kind=='T')
            {
                int same{}, rule{}, player{}, classification{}, expected{};
                if (std::fscanf(input,"%d %d %d %d %d",
                    &same,&rule,&player,&classification,&expected)!=5)
                { check(false,"complete target oracle row"); break; }
                check(Balrog3BcsTarget(same!=0,static_cast<std::uint8_t>(rule),
                    player,classification)==(expected!=0),
                    "BCS eligibility matches original team and target vcalls");
                ++targets;
            }
            else if (kind=='F')
            {
                int mode{}, override{}, expected{};
                if (std::fscanf(input,"%d %d %d",&mode,&override,&expected)!=3)
                { check(false,"complete same-team oracle row"); break; }
                check(Balrog3AllowsSameTeam(mode,override!=0)==(expected!=0),
                    "same-team exception matches original HW service vC4");
                ++teamRules;
            }
            else if (kind=='S')
            {
                int bcs{}, deadline{}, byte{}, ground{};
                unsigned accuracy{}, expected{};
                if (std::fscanf(input,"%d %d %d %d %u %u",
                    &bcs,&deadline,&byte,&ground,&accuracy,&expected)!=6)
                { check(false,"complete spread oracle row"); break; }
                check(std::bit_cast<unsigned>(Balrog3PrimarySpread(Balrog3Base,
                    bcs!=0,std::bit_cast<float>(accuracy),deadline!=0,byte!=0,
                    ground!=0))==expected,
                    "MP and client spread match original instruction float bits");
                ++spreads;
            }
            else { check(false,"known original oracle row type"); break; }
        }
        if (input) std::fclose(input);
        check(modes==256 && targets==96 && teamRules==1024 && spreads==192 &&
            rows==1568,"all original oracle rows executed");
    }
    std::printf("Balrog firing state: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
