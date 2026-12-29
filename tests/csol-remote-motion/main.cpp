// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/scenario/core/remote_motion.hpp"
#include <cstdio>
#include <limits>

namespace
{
using Motion = csol::client::RemoteMotion;
Motion motion;
int checks, failures;
void Check(bool ok, const char* name)
{
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL %s\n", name); }
}
Motion::Point out{};
bool At(float t, float x, int message = 1, int model = 9, unsigned id = 2)
{ return motion.Sample(id,model,message,t,{x,x/2,7},out); }
void Begin(double t, unsigned session = 1)
{ motion.Begin(session,t,10+t,.125f); }
void Warm()
{
    motion.Stop();
    Begin(1);
    Check(!At(1,0), "first sample");
    Begin(1.125);
    Check(At(1.125f,32,2) && out[0]==0, "exact oldest boundary");
    Begin(1.1875);
    Check(At(1.125f,32,2) && out==Motion::Point{16,8,7}, "same packet, next frame");
}
}

int main()
{
    Warm();
    Begin(1.1875);
    Check(!At(1.125f,32,2), "no wall clock advance");
    Warm();
    Begin(1.3125);
    Check(!At(1.125f,32,2), "no extrapolation");
    Warm();
    Check(!At(1.125f,48,2), "same timestamp with changed position");
    Warm();
    Check(!At(1.125f,32,1), "packet rewind");
    Warm();
    Check(!At(.875f,32,3), "timestamp rewind");
    Warm();
    Check(!At(1.25f,161,3), "teleport");
    Warm();
    Check(!At(1.25f,33,3,11), "model replacement");
    Warm();
    Begin(1.20,2);
    Check(!At(1.25f,33,3), "new map");
    Warm();
    Begin(1.20);
    Begin(1.21);
    Check(!At(1.25f,33,3), "missed visibility frame");
    Warm();
    motion.Forget(2);
    Check(!At(1.25f,33,3), "no-interpolation boundary");
    Warm();
    Check(!At(1.25f,std::numeric_limits<float>::quiet_NaN(),3) && !At(1.25f,33,3), "invalid position");
    Warm();
    motion.Begin(1,1.25,11.25,0);
    Check(!motion.Active() && !At(1.25f,33,3), "interpolation disabled");
    Check(!At(1.25f,33,3,9,8192), "entity bounds");
    for (unsigned id : {1u, 2u, 32u, 33u})
    {
        motion.Stop();
        Begin(1);
        const Motion::Point initial{11, 6, 3};
        Motion::Point host = initial;
        Check(!motion.Sample(id,9,1,1,{0,0,7},out,host.data()), "player draw needs history");
        Begin(1.125);
        Check(motion.Sample(id,9,2,1.125f,{32,16,7},out,host.data()), "presentation reserved");
        auto restore = [&] { motion.RestorePlayer(1,id,9,2,1.125f,host.data()); };
        auto clone = host;
        motion.RestorePlayer(1,id,9,2,1.125f,clone.data());
        Check(clone == initial, "no reapplication to a copy");
        motion.RestorePlayer(1,id,9,2,1.25f,host.data());
        motion.RestorePlayer(1,id,9,3,1.125f,host.data());
        motion.RestorePlayer(1,id,8,2,1.125f,host.data());
        motion.RestorePlayer(2,id,9,2,1.125f,host.data());
        motion.RestorePlayer(1,0,9,2,1.125f,host.data());
        Check(host == initial, "different message, model, slot or session");
        host[2] = 8;
        restore();
        Check(host == Motion::Point{11,6,8}, "deliberate model offset survives");
        host = initial;
        restore();
        restore();
        Check(host == (id <= 32 ? out : initial), "repair exact reversion once, players only");
        host = initial;
        if (id == 1) motion.Stop();
        else if (id == 2) motion.Forget(id);
        else Begin(1.1875);
        restore();
        Check(host == initial, "draw cannot escape its frame or owner");
    }
    Warm();
    Motion::Point host{11,6,3};
    Check(!motion.Sample(2,9,2,1.125f,{32,16,7},out,host.data()), "do not share monster and player history");
    Begin(1.25);
    Check(motion.Sample(2,9,3,1.25f,{48,24,7},out,host.data()), "presentation before resubmit");
    Check(!motion.Sample(2,9,3,1.25f,{52,26,7},out,host.data()), "replaced sample refused");
    motion.RestorePlayer(1,2,9,3,1.25f,host.data());
    Check(host == Motion::Point{11,6,3}, "rejected resubmit clears presentation");
    const auto middle = [](Motion::Point a, Motion::Point b, Motion::Point c, bool seen = false) {
        motion.Stop();
        Motion::Point host{};
        for (int i = 0; i < 3; ++i)
        {
            const float t = 4 + i/16.f;
            Begin(seen && i == 2 ? 4.171875 : t);
            motion.Sample(2,9,i+1,t,i==0 ? a : i==1 ? b : c,out,host.data());
            if (seen && i == 1)
            {
                Begin(4.15625);
                Check(motion.Sample(2,9,2,t,b,out,host.data()), "late packet, endpoint already visible");
            }
        }
        Begin(4.1875);
        Check(motion.Sample(2,9,3,4.125f,c,out,host.data()), "render middle of three packets");
        return out;
    };
    Check(middle({0,0,0},{6,0,0},{18,0,0}) == Motion::Point{8,0,0}, "batched walking commands");
    Check(middle({0,0,0},{6,0,0},{18,0,0},true) == Motion::Point{6,0,0}, "never change a used endpoint");
    Check(middle({0,0,0},{6,0,0},{12,0,0}) == Motion::Point{6,0,0}, "constant speed preserved");
    Check(middle({0,0,0},{6,0,0},{6,0,0}) == Motion::Point{6,0,0}, "stop without drift");
    Check(middle({6,0,0},{6,0,0},{12,0,0}) == Motion::Point{6,0,0}, "no motion before an input");
    Check(middle({0,0,0},{6,0,0},{-6,0,0}) == Motion::Point{6,0,0}, "preserve reversal");
    Check(middle({0,0,0},{6,0,0},{18,3,0}) == Motion::Point{6,0,0}, "do not cut corners");
    Check(middle({0,0,0},{6,0,0},{18,0,1}) == Motion::Point{6,0,0}, "preserve stair and jump height");
    Check(middle({0,0,0},{6,0,0},{60,0,0}) == Motion::Point{6,0,0}, "reject excess correction");
    motion.Stop();
    Begin(2);
    for (unsigned i = 1; i <= 1024; ++i)
        Check(!At(2,float(i),1,9,7*i), "independent sparse entities");
    Begin(2.125);
    for (unsigned i = 1; i <= 1024; ++i)
        Check(At(2.125f,float(i+1),2,9,7*i) && out[0]==i, "no slot collision");
    Check(!At(2.125f,900,2,9,2), "no eviction of current occupants");
    Begin(2.25);
    Begin(2.375);
    Check(!At(2.375f,900,3,9,2), "recycled slots have no history");
    motion.Stop();
    float previous{};
    double residual{}, raw{};
    for (int i = 0; i <= 600; ++i)
    {
        const int stamp = (i/3)*3;
        const double t = 20 + i/60.;
        const double jitter = (i%2 ? .004 : -.004);
        motion.Begin(2,t+jitter,t,.1f);
        const bool ok = At(float(20+stamp/60.),float(stamp),stamp+1);
        if (i > 10)
        {
            Check(ok && out[0] >= previous && out[0] <= stamp, "bracketed monotone walk");
            residual += std::abs(out[0]-previous-1);
            raw += 2*.004*60;
        }
        previous = out[0];
    }
    Check(residual < raw*.25, "packet clock variation suppressed across history wrap");
    // A high-refresh observer renders several frames per server snapshot.
    // Simulate 24 Hz packets, including one missed update per second.
    for (const bool player : {false, true})
    {
        for (const float delay : {.01f, .1f})
        {
            motion.Stop();
            int unavailable = 0, stalled = 0, jumped = 0;
            int packet = 0;
            float lastX = 0;
            for (int i = 0; i < 1650; ++i)
            {
                const double t = i / 165.;
                const int received = i * 24 / 165;
                if (received % 24 != 19) packet = received;
                const float stamp = float(40 + packet / 24.);
                // Periodically repeat one client time while wall time advances.
                const double now = 40 + (i - (i % 7 == 3)) / 165.;
                motion.Begin(5, now, t, delay);
                const float x = 165 * (stamp - 40);
                const bool ok = motion.Sample(player ? 2 : 47, 9, packet + 1, stamp,
                    {x,0,0}, out, player ? host.data() : nullptr);
                if (i > 165)
                {
                    if (!ok) ++unavailable;
                    else if (out[0] - lastX < .5f) ++stalled;
                    else if (out[0] - lastX > 1.5f || out[0] > x) ++jumped;
                }
                lastX = ok ? out[0] : x;
            }
            if (unavailable || stalled || jumped)
                std::printf("165 Hz player=%d delay=%.3f missed=%d stalled=%d jumped=%d\n",
                    player, delay, unavailable, stalled, jumped);
            Check(!unavailable && !stalled && !jumped, "165 Hz continuous motion between packets");
        }
    }
    Check(Motion::GaitFrame(36.25f,37) < Motion::GaitFrame(36.75f,37) &&
          Motion::GaitFrame(36.75f,37) < 36, "last gait interval keeps advancing");
    Check(Motion::GaitFrame(0,37)==0 && Motion::GaitFrame(16.5f,33)==16, "full gait cycle");
    Check(Motion::GaitFrame(4,1)==4 && Motion::GaitFrame(-1,37)==-1, "invalid gait left to host");

    motion.Stop();
    Begin(1);
    Check(!motion.Sample(47,9,1,1,{0,0,0},out,host.data(),false), "STEP pose warmup");
    Begin(1.125);
    Check(motion.Sample(47,9,2,1.125f,{12,0,0},out,host.data(),false), "STEP pose prepared");
    auto* cycle = motion.Prepared(47,host.data(),false,9,2,1.125f);
    Check(cycle && !motion.Prepared(47,out.data(),false,9,2,1.125f) &&
          !motion.Prepared(47,host.data(),true,9,2,1.125f) && !motion.Prepared(47,host.data(),false,9,3,1.125f) &&
          !motion.Prepared(47,host.data(),false,8,2,1.125f) && !motion.Prepared(47,host.data(),false,9,2,1.25f),
          "pose belongs to submitted actor and snapshot");
    if (!cycle) return 1;
    Check(motion.StepFrame(*cycle,140,37,60,35.9f)==35.9f, "first pose follows native clock");
    Begin(1.125 + 1./165);
    Check(!motion.Prepared(47,host.data(),false,9,2,1.125f), "stale pose submission expires");
    Check(motion.Sample(47,9,2,1.125f,{12,0,0},out,host.data(),false), "same STEP message resubmitted");
    const float phase = motion.StepFrame(*cycle,140,37,60,35.8f);
    Check(phase > .1f && phase < .4f, "loop advances across wrap despite backward clock correction");
    Check(motion.StepFrame(*cycle,140,37,60,35.8f)==phase &&
          motion.StepFrame(*cycle,140,37,60,20)==20, "same pass stable, old blend distinct");
    Begin(1.125 + 2./165);
    Check(motion.StepFrame(*cycle,139,65,90,12)==12, "sequence switch reanchors");
    Begin(1.125 + 3./165);
    Check(motion.StepFrame(*cycle,139,65,0,12)==12, "zero playback stays paused");
    Begin(1.125 + 4./165);
    Check(motion.StepFrame(*cycle,139,65,90,16)==16, "missed pose reanchors");
    motion.Forget(47);
    Check(!motion.Prepared(47,host.data(),false,9,2,1.125f), "hidden actor releases pose");
    motion.Stop();
    host = {32,0,0};
    Begin(2);
    Check(!motion.Sample(47,9,1,2,{16,0,0},out,host.data(),false), "new STEP uses first visible position");
    host = {4,0,0};
    Begin(2.0625);
    Check(motion.Sample(47,9,2,2.0625f,{4,0,0},out,host.data(),false) && out[0]==24,
          "STEP enters from its first visible position");
    Begin(2.125);
    Check(motion.Sample(47,9,2,2.0625f,{4,0,0},out,host.data(),false) && out[0]==16,
          "lead-in joins first packet exactly");
    Begin(2.20);
    Check(motion.Sample(47,9,2,2.0625f,{4,0,0},out,host.data(),false) && out[0]==4,
          "brief underrun holds exact newest position");
    Begin(2.35);
    Check(!motion.Sample(47,9,2,2.0625f,{4,0,0},out,host.data(),false), "prolonged outage releases pose");
    motion.Forget(47);
    host = {190,0,0};
    Begin(2.40);
    motion.Sample(47,9,3,2.4f,{0,0,0},out,host.data(),false);
    Begin(2.45);
    Check(!motion.Sample(47,9,3,2.4f,{0,0,0},out,host.data(),false), "no lead-in across teleport");
    std::printf("remote motion %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
