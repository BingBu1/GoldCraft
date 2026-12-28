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
    std::printf("remote motion %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
