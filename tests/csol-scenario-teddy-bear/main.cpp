// SPDX-License-Identifier: GPL-3.0-or-later
// Pure TeddyBear (ZT32100 / SK1003) stages against the original zs_nightmare
// SK rows. Does not exercise engine callbacks, entities or network messages.
#include "../../native/csol/scenario/bosses/teddy_bear.hpp"
#include "../../native/csol/scenario/bosses/oberon_combat.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace csol::scenario;
namespace teddy = csol::scenario::teddy;
namespace
{
int failures{};
void Require(bool condition, const char* label)
{
    if (!condition) { std::printf("FAIL %s\n", label); ++failures; }
    else std::printf("ok   %s\n", label);
}
// zbs_sk_zs_nightmare.cso SHA256 280ebdae629c7a20539be7b18e4c3084fdfea85d6532e28966d9ade985c67c4a,
// key1003 rows in physical order (Korean labels replaced; column 0 is a label).
constexpr const char* Csv =
    "temp,id,type,ratio,cooltime,aniTime,aniSeq,damageDelay,damage,damageDegree,damageHeight,damageDist,forceAttackTime,startDistMin,startDistMax,startHealthMin,startHealthMax,approachDist,startMsg,kickSide,kickUp,rushPower\r\n"
    "appear,1003,170,255,999999,11,scene_appear,0,0,0,0,0,6,0,1000,99,100,0,-1,0,0,0\r\n"
    "front,1003,171,10,7,0.7,zbs_attack1,0.5,50,90,1,9,3,0,10,54,100,0,-1,500,300,0\r\n"
    "swing,1003,172,10,5,1.5,zbs_attack2,0.5,75,180,1,9,5,0,15,53,100,0,-1,500,300,0\r\n"
    "front,1003,171,10,7,0.7,zbs_attack1,0.5,100,90,1,9,3,0,10,0,54,0,-1,500,300,0\r\n"
    "swing,1003,172,10,5,1.5,zbs_attack2,0.5,120,180,1,9,5,0,15,0,53,0,-1,500,300,0\r\n"
    "sliding,1003,173,15,10,3.3,zbs_attack_sliding,0,250,0,0,0,0,15,1000,0,100,0,-1,800,400,1000\r\n"
    "hole,1003,175,20,25,7,zbs_attack_hole,5,150,0,0,10,0,8,1000,56,100,0,-1,650,250,250\r\n"
    "hole2,1003,176,20,25,6.3,zbs_attack_hole2,5,230,0,0,10,0,8,1000,1,55,0,-1,650,250,250\r\n"
    "candy,1003,174,30,42,8.3,zbs_attack_candy,0,150,0,5,10,0,6,1000,0,100,0,-1,650,250,250\r\n"
    "meteor,1003,177,100,60,10.4,zbs_attack_meteor,0.6,200,0,5,7,0,0,1000,1,51,0,983,250,200,23\r\n"
    "change,1003,178,255,999999,8.7,scene_change,0,0,0,0,0,0,0,1000,1,50,0,982,0,0,0\r\n";

std::vector<int> Drain(teddy::Timeline& timeline, float now) { return timeline.Due(now); }
bool Same(const std::vector<int>& a, std::initializer_list<int> b)
{ return a == std::vector<int>(b); }
}

int main()
{
    BossSkillTable table; ConfigError error;
    Require(ReadBossSkills(Csv, table, error), "production SK reader parses the 11 key1003 rows");
    Require(table.rows.size() == 11 && table.groups.at(1003).size() == 11, "row/group count");
    Require(table.rows[2].damageCosine == -1.0f && table.rows[1].damageCosine != -1.0f,
        "damageDegree180 cosine is exactly -1; 90 is not");
    BossSkills skills(table);

    // Timelines (Enter schedules, event order, erase after fire).
    teddy::Timeline t;
    teddy::ScheduleSkill(teddy::Skill::Attack2, table.rows[2], t, 100.0f);
    Require(Same(Drain(t, 100.49f), {}), "Attack2: nothing before damageDelay");
    Require(Same(Drain(t, 100.5f), {teddy::EventRoundDamage}), "Attack2: 1001 at damageDelay (degree180)");
    Require(Same(Drain(t, 100.7f), {0}), "Attack2: model event 0 at 0.7");
    Require(Same(Drain(t, 101.5f), {teddy::EventEnd}) && t.Pending() == 0, "Attack2: 1003 at aniTime");
    teddy::ScheduleSkill(teddy::Skill::Blackhole, table.rows[6], t, 0.0f);
    Require(Same(Drain(t, 10.0f), {0, 1, teddy::EventEnd}), "Blackhole: common 1000@5 replaced by 0@.5,1@5,1003@7");
    teddy::ScheduleSkill(teddy::Skill::Blackhole2, table.rows[7], t, 0.0f);
    Require(Same(Drain(t, 4.6f), {0, teddy::EventRoundDamage}) && Same(Drain(t, 7.0f), {1, teddy::EventEnd}),
        "Blackhole2: 0@1, 1001@4.5, 1@4.9, 1003@6.3");
    teddy::ScheduleSkill(teddy::Skill::Change, table.rows[10], t, 0.0f);
    Require(Same(Drain(t, 9.0f), {teddy::EventEnd, 0}), "Change: list order 1003 then 0 within one dispatch");
    teddy::ScheduleSkill(teddy::Skill::SpawnEvent, table.rows[0], t, 0.0f);
    Require(Same(Drain(t, 8.0f), {0}) && Same(Drain(t, 11.0f), {teddy::EventEnd}), "SpawnEvent: 0@8, 1003@11, no damage event");
    teddy::ScheduleSkill(teddy::Skill::CandyTentacle, table.rows[8], t, 0.0f);
    Require(Same(Drain(t, 7.5f), {teddy::EventSectorDamage, 0, 1, 2, 3, 4, 5}) && Same(Drain(t, 8.3f), {teddy::EventEnd}),
        "Candy: common 1000@0 then 0..5 at 1.5/3.5/5.5/6.5/7/7.5");
    teddy::ScheduleSkill(teddy::Skill::Meteor, table.rows[9], t, 0.0f);
    Require(Same(Drain(t, 4.1f), {teddy::EventSectorDamage, 2}), "Meteor: 1000@0.6 and 2@4.1");
    t.Reset();
    Require(t.Pending() == 0 && !t.Running() && Drain(t, 1e9f).empty(), "Reset stops and drops events");

    // FSM candidate rules.
    teddy::Subject subject{2, 1000000.0f, 1000000.0f, {0, 0, 0}};
    std::array<teddy::PlayerCandidate, 2> players{{
        {1, 1, 0, true, true, {200, 0, 0}},
        {3, 1, 0, true, true, {0, 300, 0}},
    }};
    BossSkillCandidates candidates;
    Require(teddy::Candidates(skills, 1003, subject, players, 1.0f, candidates, error), "candidate scan");
    Require(candidates.priority && table.rows[candidates.entries[*candidates.priority].row].type == 170,
        "full health: SpawnEvent ratio255 has priority");
    std::optional<BossSkillCandidate> chosen;
    Require(skills.Choose(candidates, std::nullopt, chosen, error) && chosen && chosen->playerSlot == 1,
        "priority uses first (row,player) pair");
    BossSkillClocks clocks;
    skills.CommitSelection(chosen->row, 1.0f, clocks);
    Require(teddy::Candidates(skills, 1003, subject, players, 2.0f, candidates, error) && !candidates.priority &&
        candidates.total > 0, "SpawnEvent cooltime999999 removes it from the next scan");
    subject.health = 400000.0f; // 40%
    Require(teddy::Candidates(skills, 1003, subject, players, 2.0f, candidates, error) && candidates.priority &&
        table.rows[candidates.entries[*candidates.priority].row].type == 178, "40%: Change ratio255 priority");
    players[0].team = 2; players[1].flags = 0x80000000u;
    Require(teddy::Candidates(skills, 1003, subject, players, 2.0f, candidates, error) && candidates.entries.empty(),
        "same team and exact dormant flags are excluded");
    {
        std::string text = std::string(Csv).substr(0, std::string(Csv).find("\r\n") + 2);
        text += "zero,1003,171,0,1,1,zbs_attack1,0,1,90,1,9,0,0,1000,0,100,0,-1,0,0,0\r\n";
        text += "neg,1003,172,-5,1,1,zbs_attack2,0,1,90,1,9,0,0,1000,0,100,0,-1,0,0,0\r\n";
        BossSkillTable signedTable;
        Require(ReadBossSkills(text, signedTable, error), "signed ratio rows parse");
        BossSkills signedSkills(signedTable);
        teddy::Subject s{2, 100, 100, {0, 0, 0}};
        std::array<teddy::PlayerCandidate, 1> one{{{1, 1, 0, true, true, {10, 0, 0}}}};
        BossSkillCandidates fsm, common;
        BossSkillSubject cs{2, 100, 100, {0, 0, 0}};
        std::array<BossSkillPlayer, 1> cp{{{1, 1, 0, true, {10, 0, 0}}}};
        Require(teddy::Candidates(signedSkills, 1003, s, one, 1.0f, fsm, error) && fsm.entries.empty() &&
            signedSkills.Candidates(1003, cs, cp, 1.0f, common, error) && common.entries.size() == 2,
            "FSM rejects ratio<=0 rows that Oberon's common scan keeps");
    }

    // Locomotion 10939DA0.
    auto walk = teddy::SelectLocomotion(20.0f, 0.0f);
    Require(walk.kind == teddy::Locomotion::Walk && walk.framerate &&
        *walk.framerate == 20.0f * 0.0996000021696f + 0.4f, "400 exactly is walk, unclamped rate");
    auto run = teddy::SelectLocomotion(20.0f, 0.5f);
    Require(run.kind == teddy::Locomotion::Run && run.framerate && *run.framerate == 1.0f, "run rate clamps to 1");
    Require(teddy::SelectLocomotion(0, 0).kind == teddy::Locomotion::Idle && !teddy::SelectLocomotion(0, 0).framerate,
        "idle keeps framerate");

    // Chase start condition.
    const auto& front = table.rows[1];
    const auto direction = teddy::ChaseDirection({0, 0, 0}, {300, 0, 50});
    Require(direction[0] == 1.0f && direction[1] == 0.0f && direction[2] == 0.0f, "XY direction ignores Z");
    Require(teddy::ChaseDirection({1, 2, 3}, {1, 2, 9})[2] == 1.0f, "coincident XY stores (0,0,1)");
    const float distance = teddy::ChaseDistance({0, 0, 0}, {300, 0, 50});
    Require(teddy::ChaseReady(front, distance, 0.0f, direction), "inside damageDist and facing");
    Require(!teddy::ChaseReady(front, distance, 180.0f, direction), "behind is not ready");
    Require(!teddy::ChaseReady(front, front.damageDistance + 1.0f, 0.0f, direction), "outside damageDist");
    Require(!teddy::ChaseReady(table.rows[0], 0.5f, 0.0f, direction), "SpawnEvent damageDist0 only forced by time");

    // Push / sliding.
    auto slide = teddy::SlidingDirection({0, 0, 0}, {3, 4, 99});
    Require(slide[0] == 0.6f && slide[1] == 0.8f && slide[2] == 0.0f, "sliding direction is planar");
    auto push = teddy::ConfigurePush(slide, 1000.0f, 3.3f, true, true);
    const auto first = teddy::StepPush(push);
    const float expected = 1000.0f - (1000.0f / 3.3f) * 0.0333333351f;
    Require(push.speed == expected && first[2] == 10.0f, "speed decays from current speed; planar push lifts z=10");
    const float before = push.speed;
    teddy::StepPush(push);
    Require(push.speed == before - (before / 3.3f) * 0.0333333351f, "decay is geometric, not linear");
    Require(teddy::ConfigurePush({0, 0, 0}, 1, 1, false, true).direction[2] == 1.0f, "zero push direction is (0,0,1)");
    const auto knock = teddy::SlidingContactImpulse(table.rows[5]);
    Require(knock[0] == 0.0f && knock[1] == 0.0f && knock[2] == 400.0f, "sliding contact uses zero +1E28/+1E2C");

    // Event1001 round attack.
    const auto& swing = table.rows[2];
    auto hit = teddy::RoundAttack(swing, {0, 0, 0}, -36.0f, {100, 50, 0}, -36.0f);
    Require(hit && hit->damage == 75.0f && hit->impulse[0] == 500.0f * 100.0f && hit->impulse[1] == 500.0f * 50.0f &&
        hit->impulse[2] == 300.0f, "unnormalized delta times kickSide; fixed damage");
    Require(!teddy::RoundAttack(swing, {0, 0, 0}, -36.0f, {100, 0, 0}, -36.0f + swing.damageHeight + 59.06f),
        "feet band is exclusive");
    Require(!teddy::RoundAttack(swing, {0, 0, 0}, -36.0f, {swing.damageDistance, 0, 0}, -36.0f),
        "radius is strict");

    // 109361F0 velocity tail.
    auto v = teddy::ChaseVelocity({300, 400}, 250.0f);
    Require(v[0] == 0.6f * 250.0f && v[1] == 0.8f * 250.0f, "clamp to maxspeed");
    auto z = teddy::ChaseVelocity({0, 0}, 250.0f);
    Require(z[0] == 0.0f && z[1] == 0.0f, "zero planar keeps zero speed");

    std::printf("%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
