// SPDX-License-Identifier: GPL-3.0-or-later
#include "dione.hpp"
#include "oberon_combat.hpp"

#include <bit>
#include <cmath>
#include <cstdlib>

#pragma clang fp contract(off)

namespace csol::scenario::dione
{
namespace
{
// 114BBE90: one-step fast inverse square root (magic 0x5F3759D5).
float FastInverseSqrt(float square)
{
    const auto bits = std::bit_cast<std::int32_t>(square);
    const float estimate = std::bit_cast<float>(std::int32_t(0x5f3759d5 - (bits >> 1)));
    float half = square * 0.5f;
    half = half * estimate;
    half = half * estimate;
    return (1.5f - half) * estimate;
}
}

std::optional<int> BeginRepeat(int type)
{
    // 113BB4B0 table 113BBD64/113BBD38 for row.type-10; season-two zs_trace
    // uses 10..19 only. Culvert's 20..34 entries stay unsupported here.
    switch (type)
    {
    case 11: return 6;
    case 12: return 1;
    case 14: case 15: return 3;
    case 16: return 11;
    case 18: return 5;
    default: return std::nullopt;
    }
}

LocomotionChoice SelectLocomotion(float deltaX, float deltaY)
{
    // 113BF710: deltaX*deltaX + deltaY*deltaY compared with 625.0 (119B7F78)
    // then 36.0 (11794490); framerates 0.75 (Run) and 1.2 (Walk).
    const float moved = deltaX * deltaX + deltaY * deltaY;
    if (!(moved <= 625.0f)) return {Locomotion::Run, 0.75f};
    if (!(moved <= 36.0f)) return {Locomotion::Walk, 1.2000000476837158f};
    return {Locomotion::Idle, std::nullopt};
}

bool Landed(float referenceZ, float originZ, float velocityZ)
{
    // 113BFEE5: (+1E34 + 196.85 [117B1D50]) > origin.z and velocity.z <= 0.
    return referenceZ + 196.84999084472656f > originZ && velocityZ <= 0.0f;
}

bool RollStalled(float previousX, float previousY, float x, float y)
{
    const float dy = previousY - y, dx = previousX - x;
    return dy * dy + dx * dx <= 15.49996826171875f;
}

bool Enraged(float health, float maximumHealth)
{
    // 113C017B: cvtps2pd both, max*0.5 (double 117B5170) >= health.
    return static_cast<double>(maximumHealth) * 0.5 >= static_cast<double>(health);
}

std::optional<PoisonHit> PoisonBurst(const Position& ball, const Position& player,
    const Position& velocity, float kickSide, float kickUp)
{
    // 113BBEC7..113BC0A4.
    const float dz = player[2] - ball[2];
    const float truncated = static_cast<float>(static_cast<int>(std::fabs(dz)));
    if (!(39.369998931884766f > truncated)) return std::nullopt;
    const float dy = player[1] - ball[1];
    const float dx = player[0] - ball[0];
    const float square = dy * dy + dx * dx;
    if (!(38749.91796875f > square)) return std::nullopt;
    return PoisonHit{PoisonKnockback(dx, dy, square, velocity, kickSide, kickUp)};
}

Position PoisonKnockback(float dx, float dy, float square, const Position& velocity,
    float kickSide, float kickUp)
{
    const float inverse = FastInverseSqrt(square);
    const float falloff = 1.0f - (1.0f / inverse) * 0.005080010276287794f;
    return {dx * inverse * falloff * kickSide + velocity[0],
        dy * inverse * falloff * kickSide + velocity[1],
        falloff * kickUp + velocity[2]};
}

std::vector<PoisonBall> PoisonFan(float hostYaw)
{
    // 113BDE34: six layers (offset 60..40 step -4, speed 340..140 step -40),
    // six balls each (n = -1..4, yaw += n*(n+15), odd layers another -7.5).
    std::vector<PoisonBall> balls;
    int layer = 0, speed = 340;
    for (int offset = 60; offset > 36; offset -= 4, speed -= 40, ++layer)
    {
        const double drop = (static_cast<double>(layer) * 0.5 + 1.0) * 39.369998931884766;
        for (int n = -1; n <= 4; ++n)
        {
            float yaw = static_cast<float>(n * (n + 15)) + hostYaw;
            if (layer & 1) yaw = yaw - 7.5f;
            balls.push_back({yaw, static_cast<float>(speed), static_cast<float>(offset), drop});
        }
    }
    return balls;
}

std::vector<PoisonBall> PoisonVolley(float hostYaw, int repeat)
{
    // 113BE0F5 (+1E38 >= 2): three columns m=0..2 at m*(m+15)-45*(4-repeat),
    // five balls each (offset 70..54 step -4, speed 350..190 step -40) with
    // drop (k*0.3*k + 1)*39.37.
    std::vector<PoisonBall> balls;
    const int shift = 45 * (4 - repeat);
    for (int m = 0; m < 3; ++m)
    {
        const float yaw = static_cast<float>(m * (m + 15) - shift);
        int k = 0, speed = 350;
        for (int offset = 70; offset > 50; offset -= 4, speed -= 40, ++k)
        {
            const double index = static_cast<double>(k);
            const double drop = (index * 0.3 * index + 1.0) * 39.369998931884766;
            balls.push_back({hostYaw + yaw, static_cast<float>(speed), static_cast<float>(offset), drop});
        }
    }
    return balls;
}

PoisonLaunch LaunchPoison(const Position& attachment, const PoisonBall& ball)
{
    // 11530060 is the yaw-only quantized forward (z = 0).
    const auto forward = oberon::Forward(ball.yaw);
    PoisonLaunch launch;
    launch.origin = {attachment[0] + forward[0] * ball.offset,
        attachment[1] + forward[1] * ball.offset, attachment[2] + 0.0f * ball.offset};
    launch.velocity = {forward[0] * ball.speed, forward[1] * ball.speed,
        static_cast<float>(static_cast<double>(0.0f * ball.speed) - ball.dropZ)};
    return launch;
}
}
