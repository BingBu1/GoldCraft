// SPDX-License-Identifier: GPL-3.0-or-later
// Build with the same include paths and defines as ReHLDS world.cpp.
// Exercise the production query against actual engine ABI and client timing.
#include "precompiled.h"
#include "scenario_zombie_trace.h"
#include "../../native/csol/client/scenario/core/remote_motion.hpp"

server_static_t g_psvs{};
server_t g_psv{};
globalvars_t gGlobalVariables{};
client_t* host_client{};
double realtime{};
int SV_UPDATE_BACKUP = 16;
int SV_UPDATE_MASK = 15;
cvar_t sv_maxunlag{}, sv_unlagpush{};
char names[] = "\0monster_entity";
char* pr_strings = names;
#ifdef SOLID_CSOL_CONTACT
short g_csolContactMode = CSOL_CONTACT_SOLID;
#endif

namespace
{
using namespace csol::zombie;
edict_t actors[48];
client_frame_t frames[16];
entity_state_t packets[16][3];
client_t shooter;
moveclip_t line;
auto& actor = actors[33];
vec3_t shift;
csol::client::RemoteMotion motion;
int checks, failures;

void Check(bool ok, const char* reason)
{
    ++checks;
    if (ok) return;
    ++failures;
    printf("FAIL %s\n", reason);
}

float Shift()
{
    VectorClear(shift);
    const Shot shot(line);
    if (shot.padding) shot.Offset(33, &actor, shift);
    return shift[0];
}

void Prepare()
{
    Reset();
    g_psvs.maxclients = 8;
    g_psv.edicts = actors;
    sv_maxunlag.value = .5f;
    actor.v.classname = 1;
    actor.v.flags = FL_MONSTER;
    actor.v.health = 100;
    actor.v.takedamage = 1;
    actor.v.movetype = MOVETYPE_STEP;
    actor.v.modelindex = 52;
    actor.v.solid = SOLID_SLIDEBOX;
    realtime = 8;
    Bind(&actor, "models/player/zombi_host/zombi_host.mdl");
    shooter.frames = frames;
    shooter.active = TRUE;
    shooter.latency = 0;
    shooter.netchan.outgoing_sequence = 19;
    shooter.edict = &actors[1];
    shooter.edict->v.flags = FL_CLIENT;
    host_client = &shooter;
    line.passedict = shooter.edict;
    gGlobalVariables.trace_flags = Bullet;
    realtime = 10;
    for (int i = 0; i < 16; ++i)
    {
        const int slot = (18 - i) & SV_UPDATE_MASK;
        auto& frame = frames[slot];
        frame.senttime = realtime - .012 - i * .042;
        frame.entities.num_entities = 3;
        frame.entities.entities = packets[slot];
        packets[slot][0].number = 1;
        packets[slot][2].number = 44;
        auto& current = packets[slot][1];
        current.number = 33;
        current.modelindex = 52;
        current.solid = SOLID_SLIDEBOX;
        current.movetype = MOVETYPE_STEP;
        current.origin[0] = float(320 * (frame.senttime - realtime));
    }
}

void Compare(float delay)
{
    Prepare();
    CommandScope command(&shooter, int(delay * 1000));
    csol::client::RemoteMotion::Point out{};
    unsigned message = 0;
    motion.Stop();
    for (int i = 15; i >= 0; --i)
    {
        const auto& frame = frames[(18-i) & 15];
        const float x = frame.entities.entities[1].origin[0];
        motion.Begin(1, frame.senttime, frame.senttime, delay);
        motion.Sample(33, 52, ++message, float(frame.senttime), {x,0,0}, out, actor.v.origin, false);
    }
    motion.Begin(1, realtime, realtime, delay);
    Check(motion.Sample(33, 52, message, float(frames[2].senttime),
        {packets[2][1].origin[0],0,0}, out, actor.v.origin, false), "client bracket");
    Check(fabsf(out[0] + Shift()) < .01f && out[0] < -30, "shot follows rendered STEP");
    Check(VectorIsZero(actor.v.origin), "target never moved");
    shooter.latency = .05f;
    Check(fabsf(Shift() - 48) < .01f, "per-shooter latency");
    sv_maxunlag.value = .025f;
    Check(fabsf(Shift() - 40) < .01f, "server limit");
}

void Boundaries()
{
    Prepare();
    Check(Shift() == 0, "outside command");
    CommandScope cmd(&shooter, 100);
    auto& mid = packets[1][1];
    const auto saved = mid;
    mid.effects = EF_NOINTERP;
    Check(Shift() == 0, "no interpolation");
    mid = saved;
    mid.solid = 0;
    Check(Shift() == 0, "non-solid history");
    mid = saved;
    mid.number++;
    Check(Shift() == 0, "missing packet entity");
    mid = saved;
    mid.origin[1] = 200;
    Check(Shift() == 0, "teleport and return");
    mid = saved;
    mid.modelindex++;
    Check(Shift() == 0, "model changed");
    mid = saved;
    {
        CommandScope bot(nullptr, 0);
        Check(Shift() == 0, "nested bot");
    }
    Check(Shift() > 31, "shooter restored");
    line.passedict = &actors[2];
    line.passedict->v.flags = FL_CLIENT;
    Check(Shift() == 0, "different shooter");
    line.passedict = shooter.edict;
    gGlobalVariables.trace_flags = 0;
    Check(Shift() == 0, "non-bullet");
    gGlobalVariables.trace_flags = FTRACE_SIMPLEBOX;
    Check(!Shot(line).padding, "simple box");
    gGlobalVariables.trace_flags = Bullet;
    line.maxs2[2] = 36;
    Check(!Shot(line).padding, "movement");
    line.maxs2[2] = 0;
    line.type = MOVE_NOMONSTERS;
    Check(!Shot(line).padding, "ignore monsters");
    line.type = MOVE_NORMAL;
    Bind(&actor, "models/player/zombi_host/zombi_host.mdl");
    Check(Shift() == 0, "same-model lease reuse");
    Reset();
    Check(!Shot(line).padding, "world reset");
}
}

int main()
{
    Compare(.01f);
    Compare(.1f);
    Boundaries();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
