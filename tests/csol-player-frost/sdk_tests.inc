// SPDX-License-Identifier: GPL-3.0-or-later
namespace frost_test
{
void EntriesAndLabels()
{
    {
        Fixture f;const auto state=f.State();const int before=f.resets;
        for(const float duration:{0.0f,-1.0f})
        {
            bool changed=true;ConfigError error;
            Check(f.Frost(duration,100,changed,error)&&!changed&&error.message.empty(),
                "nonpositive duration is a successful no-op");
        }
        Check(state->monsterMotion.Empty()&&state->labels.empty()&&f.resets==before,
            "no-op creates neither ring entry nor label nor reset callback");
        for(int field=0;field<3;++field)
        {
            bool changed=true;ConfigError error;const float invalid=std::numeric_limits<float>::quiet_NaN();
            f.globals.time=field==0?invalid:10;
            Check(!f.Frost(field==1?invalid:5,field==2?invalid:100,changed,error)&&!changed&&!error.message.empty(),
                "nonfinite clock duration or cap is an explicit service failure");
        }
        f.globals.time=std::numeric_limits<float>::max();bool changed=true;ConfigError error;
        Check(!f.Frost(std::numeric_limits<float>::max(),100,changed,error)&&!changed,
            "overflowed status deadline fails before modifying the ring");
        f.globals.time=10;
        Check(state->monsterMotion.Empty()&&state->labels.empty(),"invalid requests do not partially install state");
    }
    for(const float speed:{.5f,1.0f,2.0f,2.25f,100.0f})
    {
        Fixture f;bool changed{};ConfigError error;
        Check(f.Frost(5,speed,changed,error)&&changed,"new frost reports applied with successful service");
        const auto state=f.State();Require(state->labels.size()==1,"one initial frost label exists");
        const auto first=state->labels.front();
        Check(first.id!=0&&first.type==(speed<=2?4:3)&&first.group==0&&!first.style&&
            first.motionStatus==53&&first.deadline==15&&first.createdAt==10,
            "frost uses original style-zero type threshold and stable status ownership");
        Check(f.player->pev->maxspeed==speed&&f.player->pev->gravity==1,"frost cap applies while gravity is preserved");
        f.globals.time=11;changed=true;
        Check(f.Frost(3,1,changed,error)&&!changed,"short repeat succeeds without extending status");
        Check(state->labels.size()==2&&state->labels[1].id!=first.id&&state->labels[1].deadline==14&&
            state->labels[1].motionStatus==53,"short repeat still creates its own independent lifetime label");
        Check(f.player->pev->maxspeed==speed,"short repeat label never replaces existing speed cap");
        changed=true;Check(f.Frost(4,1,changed,error)&&!changed,"equal deadline repeat is also successful and unchanged");
        Check(state->labels.size()==3&&state->labels[2].id!=state->labels[1].id,
            "equal repeat does not reuse label identity");
        changed=false;Check(f.Frost(6,80,changed,error)&&changed,"later deadline extends status and applies new cap");
        Check(f.player->pev->maxspeed==80&&state->labels.size()==4,"later repeat has new cap and fourth separate label");
        const auto unrelated=f.runtime->InstallSkillLabel(f.Handle(),7,0,100);
        Check(f.runtime->RemoveMonsterFrost(f.Handle())&&!state->monsterMotion.Contains(53)&&
            state->labels.size()==1&&state->labels[0].id==unrelated,
            "explicit frost removal deletes every owned label and preserves unrelated label");
        Check(f.player->pev->maxspeed==250&&f.player->pev->gravity==1,"last removal takes ordinary movement branch");
    }
    for(const int immunity:{-2,-1,0,1})
    {
        Fixture f;CSOLScenarioStatBuff buff;buff.slowImmunity=immunity;buff.mask=8;buff.protection=true;
        f.Buff(buff);bool changed=true;ConfigError error;const int before=f.resets;
        Check(f.Frost(5,100,changed,error)&&changed==(immunity<0),"A8 immune result is normal service success");
        Check(f.State()->labels.size()==(immunity<0?1u:0u)&&f.resets==before+(immunity<0?1:0),
            "A8 immunity skips label and reset; damage protection alone does not imply slow immunity");
    }
    {
        Fixture f;CSOLScenarioStatBuff buff;buff.slowImmunity=1;buff.expires=10;f.Buff(buff);
        bool changed{};ConfigError error;
        Check(f.Frost(5,100,changed,error)&&changed,"expired immunity at equality cannot reject frost");
    }
}

void TrapAndFrost()
{
    {
        Fixture f;f.player->pev->velocity=Vector(9,8,7);const int before=f.resets;f.Trap(5);
        const auto state=f.State();Require(state->labels.size()==1,"trap label installed through common status path");
        const auto label=state->labels[0];
        Check(label.type==4&&!label.style&&label.group==0&&label.motionStatus==17,
            "trap enable-one creates original type-four label");
        Check(f.resets==before+2&&f.player->pev->maxspeed==1&&f.player->pev->gravity==10&&
            f.player->pev->velocity==g_vecZero,"trap retains wrapper reset plus touch reset and clears velocity");
        const int resets=f.resets;bool caught=true;ConfigError error;
        Check(f.Trap(20,caught,error)&&!caught&&f.resets==resets&&state->labels.size()==1,
            "present trap prevents duplicate capture without duplicating labels");
        f.Frost(10,.5f);
        Check(f.player->pev->maxspeed==.5f&&f.player->pev->gravity==10,
            "frost winning after trap preserves already-applied gravity ten");
        f.globals.time=16;Check(f.runtime->UpdatePlayerBuffs(*f.player,16),"actual expiry updater consumes elapsed trap");
        Check(!state->monsterMotion.Contains(17)&&state->monsterMotion.Contains(53)&&
            f.player->pev->gravity==10&&f.player->pev->maxspeed==.5f,
            "trap expiry under frost never restores saved gravity prematurely");
        Check(state->labels.size()==1&&state->labels[0].motionStatus==53,
            "trap natural label expiry does not delete frost label");
        Check(f.runtime->RemoveMonsterFrost(f.Handle())&&f.player->pev->gravity==1,
            "ordinary branch restores normal gravity after final frost is removed");
    }
    {
        Fixture f;f.Frost(20,.5f);f.Trap(10);
        Check(f.player->pev->maxspeed==.5f&&f.player->pev->gravity==1,
            "frost applied before trap keeps ordinary gravity when it wins selection");
        Check(f.runtime->RemoveMonsterFrost(f.Handle())&&f.player->pev->maxspeed==1&&f.player->pev->gravity==10,
            "removing frost exposes and applies the still-live trap");
        Check(f.State()->labels.size()==1&&f.State()->labels[0].motionStatus==17,
            "frost removal preserves separate trap label ownership");
    }
    {
        Fixture f;CSOLScenarioStatBuff buff;buff.group=0;buff.gravityPriority=-1;buff.gravityResistance=.5f;
        buff.slowPriority=-1;buff.slowResistance=.25f;f.Buff(buff);f.Trap(5);
        Check(f.player->pev->maxspeed==63.25f&&f.player->pev->gravity==5.5f,
            "trap independently applies B0/C0 speed and B8/C4 gravity resistance");
    }
    {
        Fixture f;CSOLScenarioStatBuff buff;buff.slowImmunity=0;f.Buff(buff);
        const int before=f.resets;f.player->pev->velocity=Vector(9,8,7);bool caught{};ConfigError error;
        Check(f.Trap(5,caught,error)&&caught,"immune trap target still consumes original touch successfully");
        Check(f.State()->monsterMotion.Empty()&&f.State()->labels.empty()&&f.resets==before+1&&
            f.player->pev->velocity==g_vecZero&&f.player->pev->gravity==1,
            "immune touch still performs extra reset and velocity zero without inserting status");
    }
    for(const bool trapFirst:{false,true})
    {
        Fixture f;if(trapFirst){f.Trap(10);f.Frost(20,1);}else{f.Frost(20,1);f.Trap(10);}
        Check(f.State()->monsterMotion.Select(250).id==(trapFirst?53:17),
            "equal-cap real entry ordering picks the later status");
        Check(f.player->pev->gravity==10,"trap gravity remains ten in both equal-cap application orders");
    }
}

void CachedWeaponAndExpiry()
{
    {
        Fixture f;CSOLScenarioStatBuff buff;buff.group=0;buff.slowPriority=-1;buff.slowResistance=.5f;f.Buff(buff);
        f.Frost(10,100);const auto state=f.State();
        Check(state->monsterMotionWeaponSpeed==250&&f.player->pev->maxspeed==175,
            "first frost uses cached ordinary weapon speed");
        for(const auto pair:{std::pair{200.0f,175.0f},std::pair{120.0f,120.0f},std::pair{350.0f,175.0f}})
        {
            f.weaponSpeed=pair.first;f.player->ResetMaxSpeed();
            Check(state->monsterMotionWeaponSpeed==250&&f.player->pev->maxspeed==pair.second,
                "active weapon switching changes only final positive weapon cap, never cached base");
        }
        Check(f.runtime->RemoveMonsterFrost(f.Handle())&&state->monsterMotionWeaponSpeed==350,
            "ordinary branch refreshes cache once final status is gone");
        f.Frost(5,100);Check(f.player->pev->maxspeed==225,"new frost now uses new ordinary cache");
    }
    {
        Fixture f;CSOLScenarioStatBuff buff;buff.group=0;buff.slowPriority=-1;buff.slowResistance=2;f.Buff(buff);
        f.Frost(10,100);f.player->m_pActiveItem=nullptr;f.weaponSpeed=240;f.player->ResetMaxSpeed();
        Check(f.player->pev->maxspeed==400&&f.State()->monsterMotionWeaponSpeed==250,
            "active ring with no weapon has no final weapon clamp and preserves old base");
        f.runtime->RemoveMonsterFrost(f.Handle());
        Check(f.State()->monsterMotionWeaponSpeed==240,"ordinary no-weapon fallback also refreshes cached base");
        f.Frost(5,100);Check(f.player->pev->maxspeed==380,"next no-weapon frost uses cached fallback 240");
    }
    {
        Fixture f;f.Frost(5,100);const auto state=f.State();f.weaponSpeed=210;f.globals.time=15;
        Check(f.runtime->UpdatePlayerBuffs(*f.player,15),"expiry updater accepts exact deadline");
        Check(state->monsterMotion.Contains(53)&&!state->monsterMotionApplied&&state->labels.size()==1&&
            f.player->pev->maxspeed==210&&state->monsterMotionWeaponSpeed==210,
            "equality retains ring and label but routes movement through ordinary branch");
        const int before=f.resets;Check(f.runtime->UpdatePlayerBuffs(*f.player,15)&&f.resets==before,
            "same equality frame does not repeatedly reset an already inactive ring");
        f.globals.time=std::nextafter(15.0f,16.0f);
        Check(f.runtime->UpdatePlayerBuffs(*f.player,f.globals.time)&&state->monsterMotion.Empty()&&state->labels.empty(),
            "first later instant clears ring and its independently expiring label");
    }
    {
        Fixture f;f.Trap(5);f.globals.time=15;
        Check(f.runtime->MonsterTrapActive(f.Handle(),15),"trap presence at equality still blocks recapture");
        Check(f.runtime->UpdatePlayerBuffs(*f.player,15)&&f.player->pev->gravity==1&&
            f.runtime->MonsterTrapActive(f.Handle(),15),"ordinary gravity resets despite retained equality trap record");
    }
    {
        Fixture f;auto state=f.State();bool active=true;ConfigError error;
        Check(!f.runtime->ApplyMonsterStatusMovement(*f.player,std::numeric_limits<float>::quiet_NaN(),10,active,error)&&
            !active&&!error.message.empty()&&state->monsterMotionWeaponSpeed==250,
            "invalid weapon speed does not poison ordinary cache");
    }
}

void LifetimesAndReentry()
{
    {
        Fixture f;f.Trap(10);f.Frost(20,.5f);const auto state=f.State();
        const auto life=state->monsterLifeSerial;const auto unrelated=f.runtime->InstallSkillLabel(f.Handle(),7,0,100);
        f.NewLife();
        Check(state->monsterLifeSerial==life+1&&state->monsterMotion.Empty()&&!state->monsterTrapPending&&
            !state->monsterTrapMovementApplied&&!state->monsterMotionApplied&&state->monsterTrapUntil==0,
            "life reset clears both motion statuses and every pending/applied marker");
        Check(state->labels.size()==1&&state->labels[0].id==unrelated&&f.player->pev->gravity==1&&
            f.player->pev->maxspeed==250,"life reset removes only motion labels and recomputes ordinary movement");
    }
    for(const bool trap:{false,true})
    {
        Fixture f;const auto state=f.State();const auto life=state->monsterLifeSerial;
        f.afterReset=[&]
        {
            f.afterReset={};f.NewLife();f.Frost(50,47);f.player->pev->velocity=Vector(4,5,6);
        };
        bool changed=true;ConfigError error;
        const bool result=trap?f.Trap(5,changed,error):f.Frost(5,100,changed,error);
        Check(!result&&state->monsterLifeSerial==life+1,"old status entry observes Reset callback life replacement");
        Check(state->monsterMotion.Contains(53)&&!state->monsterMotion.Contains(17)&&state->labels.size()==1&&
            state->labels[0].motionStatus==53&&state->labels[0].deadline==60&&
            f.player->pev->maxspeed==47&&f.player->pev->velocity==Vector(4,5,6),
            "old trap or frost continuation cannot clear or overwrite freshly reset life state");
        Check(!state->monsterTrapPending,"old pending destructor does not leave new life latched");
    }
    {
        Fixture f;auto old=f.State();f.afterReset=[&]
        {f.afterReset={};f.runtime->SetProfile(*f.player,{});f.player->pev->maxspeed=321;};
        bool changed{};ConfigError error;
        Check(!f.Frost(5,100,changed,error),"registry replacement during reset cancels old frost service");
        Check(f.State()!=old&&f.State()->monsterMotion.Empty()&&f.State()->labels.empty()&&
            f.player->pev->maxspeed==321,"replacement registry is not mutated through retained old state");
    }
    {
        Fixture f;f.afterReset=[&]{f.afterReset={};++f.ed->serialnumber;f.player->pev->maxspeed=333;};
        bool changed{};ConfigError error;
        Check(!f.Frost(5,100,changed,error)&&f.player->pev->maxspeed==333,
            "actual SDK EHANDLE serial reuse cancels old entry without late writes");
    }
    {
        Fixture f;f.Frost(5,100);f.globals.time=16;const auto state=f.State();
        f.afterReset=[&]{f.afterReset={};f.NewLife();f.Frost(50,55);};
        Check(!f.runtime->UpdatePlayerBuffs(*f.player,16),"expiry Reset callback changing life cancels stale updater");
        Check(state->labels.size()==1&&state->labels[0].deadline==66&&f.player->pev->maxspeed==55&&
            !state->updatingBuffs,"old updater leaves fresh labels and releases its recursion guard");
    }
    {
        Fixture f;f.Frost(5,100);f.globals.time=16;const int before=f.resets;
        f.afterReset=[&]{Check(f.runtime->UpdatePlayerBuffs(*f.player,16),"nested updater returns without reentering expiry reset");};
        Check(f.runtime->UpdatePlayerBuffs(*f.player,16)&&f.resets==before+1&&!f.State()->updatingBuffs,
            "updater reentrancy guard bounds Reset recursion and is released afterward");
    }
    {
        Fixture f;f.afterReset=[&]{f.guardValid=false;};bool caught=true;ConfigError error;
        Check(!f.Trap(5,caught,error)&&!caught,"trap removal in reset callback cancels touch");
        Check(f.State()->monsterMotion.Empty()&&f.State()->labels.empty()&&!f.State()->monsterTrapPending&&
            f.player->pev->gravity==1,"same-life cancellation removes only failed trap state and recalculates movement");
    }
    {
        Fixture f;bool caught=true;ConfigError error;const int before=f.resets;
        Check(!f.Trap(5,caught,error,[&]{f.NewLife();return true;})&&!caught&&f.State()->monsterMotion.Empty(),
            "prepare callback replacing life cannot install a late trap");
        Check(f.resets==before&&!f.State()->monsterTrapPending,"empty new life needs no movement reset and inherits no pending trap");
    }
    for(int kind=0;kind<3;++kind)
    {
        Fixture f;bool changed=true;ConfigError error;
        if(kind==0)runtimeCurrent=false;
        if(kind==1)f.player->has_disconnected=true;
        if(kind==2)f.player->pev->flags|=FL_KILLME;
        Check(!f.Frost(5,100,changed,error)&&!changed,"revoked session disconnected player or kill flag rejects admission");
    }
}

void BuffContracts()
{
    Fixture f;
    for(const int group:{3,1,2,1,0}){CSOLScenarioStatBuff b;b.group=group;f.Buff(b);}
    const auto state=f.State();std::vector<int> groups;
    for(const auto& b:state->buffs)groups.push_back(b.group);
    Check(groups==std::vector<int>{0,1,1,2,3},"real buff insertion provides ordered contiguous groups to resistance reducer");
    for(const bool gravity:{false,true})
    {
        CSOLScenarioStatBuff b;if(gravity)b.gravityResistance=std::numeric_limits<float>::infinity();
        else b.slowResistance=std::numeric_limits<float>::quiet_NaN();
        Check(!f.runtime->InstallStatBuff(f.Handle(),b)&&state->buffs.size()==5,
            "new resistance fields are validated before installation");
    }
    struct Condition final:CSOLScenarioBuffCondition
    {
        bool Evaluate(CSOLMonsterDamageCall&,bool&,ConfigError&) override
        {throw std::runtime_error("motion must not invoke damage condition callbacks");}
    };
    CSOLScenarioStatBuff b;b.slowPriority=-1;b.slowResistance=.5f;b.condition=std::make_shared<Condition>();f.Buff(b);
    f.Frost(5,100);Check(f.player->pev->maxspeed==175,"motion reads active buff directly without condition invocation");
}
}
int main()
{
    using namespace frost_test;
    try{EntriesAndLabels();TrapAndFrost();CachedWeaponAndExpiry();LifetimesAndReentry();BuffContracts();}
    catch(const std::exception& e){++failures;std::cerr<<"EXCEPTION "<<e.what()<<'\n';}
    std::cout<<"player_frost_sdk checks="<<checks<<" failures="<<failures<<'\n';return failures?1:0;
}
