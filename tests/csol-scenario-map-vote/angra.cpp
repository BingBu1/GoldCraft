// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/scenario/bosses/angra.hpp"
#include "../../native/csol/scenario/core/classic_maps.hpp"
#include "../../native/csol/scenario/core/difficulty.hpp"
#include "../../native/csol/scenario/core/map_support.hpp"

#include <array>
#include <iostream>
#include <set>

using namespace csol::scenario;

void AngraChecks(ResourceFileApi files, void (*check)(bool, const char*))
{
    check(HasMapGameplay("zs_angra",1) && !HasMapGameplay("zs_angra",0) &&
        !FindClassicMap(117), "only the original pursuit manager");
    MapResources map;
    ResourceError error;
    ConfigError detail;
    const auto load=[&]() { return map.BeginMapFromCatalog(RulesProfile::StandardVer2,
        "zs_angra",files,error,117); };
    if (!load()) {
        std::cerr << error.path << " " << error.detail.message << '\n';
        check(false,"original map catalog");
        return;
    }
    const auto& t=*map.Tables();
    const auto* boss=t.monsterTypes.Find(angra::Record);
    check(t.mapId==117 && t.difficultyLimit && *t.difficultyLimit>=6 && t.triggerRules &&
        !t.chaosRoutes && t.rounds.rows.size()==2 && t.waves.rows.size()==231 &&
        boss && boss->skill==1000 && boss->health==1500000, "original two stages and monster record");
    const auto& row=t.waves.rows.at(24);
    check(row.waveId==51 && row.spawnPoint==5 && row.startTime==10 && row.endTime==0 &&
        t.waves.source.records.at(row.recordIndex).fields.at(3)=="\x60","untouched original wave time cell");
    check(std::count_if(t.waves.rows.begin(),t.waves.rows.end(),[](const auto& wave){
        return wave.waveId==100 && wave.spawnPoint==201 && wave.startTime==12 &&
            wave.types.size()==1 && wave.types.front()==angra::Record;
    })==1, "one boss spawn at 12 seconds");
    for (int grade=1; grade<=6; ++grade) {
        DifficultyResources difficulty,replay;
        check(load() && difficulty.BeginMap("zs_angra", grade, files, error) &&
            map.ApplyDifficulty(difficulty,detail) && map.AppliedDifficulty()==grade &&
            difficulty.PrepareSelection(grade,replay,detail) && map.CheckDifficulty(replay,detail),
            "original grade loads independently");
        if (!map.Tables()) return;
        const auto* selected=map.Tables()->monsterTypes.Find(angra::Record);
        if (!selected) { check(false,"difficulty lost boss"); return; }
        const auto hp=selected->health;
        std::cout << "grade=" << grade << " boss=" << hp << '\n';
        check(hp>0 && map.ApplyDifficulty(replay,detail) &&
            map.Tables()->monsterTypes.Find(angra::Record)->health==hp &&
            map.Reload(files,error) && map.Tables()->mapId==117 && map.Tables()->rounds.rows.size()==2,
            "grade replay is idempotent");
    }
    BossSkillResources resource;
    const auto read = [&]() { return resource.Load("zs_angra",files,[](const void*){return true;},nullptr,error); };
    if (!read() || !resource.Snapshot()) { check(false, "actual boss skills"); return; }
    const auto skills=resource.Snapshot();
    const auto& rows=skills->Table().rows;
    std::set<int> types;
    std::set<std::size_t> visited;
    // Distance 300 lies inside all original start-distance intervals.
    const std::array<BossSkillPlayer,3> clients{{
        {1,1,0,true,{300,0,0}}, {2,2,0,false,{300,0,0}}, {32,2,0,true,{300,0,0}}}};
    for (int hp=1;hp<=200;++hp) {
        BossSkillCandidates candidates;
        check(skills->Candidates(1000,{1,float(hp),200,{}},clients,10,candidates,detail),
            "original health and distance gates");
        for (const auto& candidate:candidates.entries) {
            visited.insert(candidate.row);
            check(candidate.playerSlot==32,"excluded dead and allied slots");
            const auto& r=rows.at(candidate.row);
            types.insert(r.type);
            const bool airOnly=r.type==56 || r.type==58 || r.type==59 || r.type==60;
            check(angra::Allowed(r.type,true)==(r.type!=55) && angra::Allowed(r.type,false)==!airOnly,
                "ground and flight skill rows");
        }
    }
    check(visited.size()==61 && rows.size()==61 &&
        types==std::set<int>{46,47,48,49,50,51,52,53,54,55,56,58,59,60,250,251},
        "all 61 original rows in 16 skill types covered");
    for (std::size_t i=0;i<rows.size();++i) {
        const auto type=rows[i].type;
        BossSkillClocks timers{};
        check(skills->CommitSelection(i,100,timers),"schedule original skill");
        WaveSchedule schedule{10,90,101};
        check(angra::SetWaveClock(type,100,schedule,timers)==(type==250 || type==251),
            "only the two table actions alter the manager clock");
        if (type==250 || type==251) {
            check(timers.end.deadline==-1 && timers.end.startedAt==-1 && timers.selection.deadline==-1 &&
                timers.selection.startedAt==-1 && schedule.start==10 && schedule.elapsed==90 &&
                schedule.nextThink==(type==250 ? 100099.0f : 100.0f),"preserve wave origin and release timers");
            check(CheckWaveSchedule(schedule,100,100)==(type==250 ? ScheduleStep::Waiting : ScheduleStep::Dispatch),
                "pause and resume obey half second dispatch");
            RequestWaveUpdate(schedule);
            check(CheckWaveSchedule(schedule,100,100)==ScheduleStep::Dispatch,"next wave releases pause");
        } else check(schedule.nextThink==101,"unrelated skill leaves manager clock alone");
    }
    const auto bite=std::find_if(rows.begin(),rows.end(),[](const auto& r){return r.type==48;});
    if (bite!=rows.end()) {
        const auto id=std::size_t(bite-rows.begin());
        const auto original=bite->damageDistance;
        check(skills->ExtendAngraBite(id) && bite->damageDistance==original+1.5f &&
            read() && resource.Snapshot()!=skills && resource.Snapshot()->Table().rows.at(id).damageDistance==original,
            "new skill table cannot inherit a prior bite adjustment");
    }
    for (int action:{30,33}) for (int first:{1,2}) {
        angra::Buttons buttons;
        check(!buttons.Press(22,first) && !buttons.Press(action,3) && !buttons.mask &&
            !buttons.Press(action,first) && !buttons.Press(action,first) && !buttons.Complete() &&
            buttons.Press(action,3-first)==(action==30?409:408) && buttons.Complete(),
            "two distinct switches in either order only inside the active window");
    }
    check(!angra::Landing(0,196.85f,0) && !angra::Landing(0,130,1) && angra::Landing(0,130,0) &&
        angra::FlightScale(56)==3.0f && angra::FlightScale(58)==3.5f &&
        angra::FlightScale(59)==2.7f && angra::FlightScale(60)==1.5f,
        "landing plane, vertical speed and flight multipliers");
    check(angra::NextSequence(9)==23 && angra::NextSequence(18)==19 && angra::NextSequence(19)==24 &&
        angra::NextSequence(20)==21 && angra::NextSequence(27)==28 && angra::NextSequence(29)==-1 &&
        angra::Repetitions(52)==10 && angra::Repetitions(53)==11 && angra::Repetitions(54)==8 &&
        angra::Repetitions(60)==3,"sequencing and attack repeats");
    check(angra::QuakeFalloff(0,100)==1.0f && angra::QuakeFalloff(90,100)==0.5f &&
        angra::SpineAt(50,3,1,0).yaw==0 && angra::SpineAt(51,3,0,1).yaw==45 &&
        angra::SpineAt(51,1,0,1).yaw==15,"quake and alternating spine geometry");
    std::cout << "skillRows=" << visited.size() << " skillTypes=" << types.size() << '\n';
}
