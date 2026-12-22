// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Numeric stages of CSO CDioneImprov (MP 39f962f3..., ctor 113BB410, vtable
// 119B797C; record ids 30300/30500). Pure float code only: the live behavior
// supplies entity, team, lease, damage and message gates. Evidence:
// docs/2026-11-06_分析-狄奥妮BOSS原版行为取证-report.md.

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#pragma clang fp contract(off)

namespace csol::scenario::dione
{
using Position = std::array<float, 3>;

inline constexpr std::int32_t TypeId = 30300;
inline constexpr std::int32_t CulvertTypeId = 30500;

// Resources named inside 113BB410..113C0600 and the poison sprite 122BB448
// (precached by 11551E0E).
inline constexpr char PoisonSpitSound[] = "zombi/dione/zbs_poison_spit.wav";
inline constexpr char LandingSound[] = "zombi/dione/appear2.wav";
inline constexpr char PoisonSprite[] = "sprites/poison.spr";
// v16C 1096AD10 looks up "death1" (the shared CZombiBossImprov looks up "death").
inline constexpr char DeathSequence[] = "death1";

// Raw model sequence indices compared/written by v140 113BF7B0.
inline constexpr int SequenceAppearLaunch = 1; // finished -> launch, set 2
inline constexpr int SequenceAppearAir = 2;
inline constexpr int SequenceAppearLand = 3;
inline constexpr int SequenceRollStart = 13;   // finished -> push, set 14
inline constexpr int SequenceRollLoop = 14;    // dust while playing

// .data 11D986AC: type14/15 delay after each pass, indexed by +1E38 (3..1).
inline constexpr std::array<float, 4> SpineDelays{0.0f, 0.44999998807907104f,
    1.7999999523162842f, 0.44999998807907104f};
// .data 11D986B8: type16 delay indexed by +1E38 (11..1).
inline constexpr std::array<float, 12> BurstDelays{0.44999998807907104f, 0.5f,
    0.44999998807907104f, 0.44999998807907104f, 0.550000011920929f,
    0.44999998807907104f, 0.44999998807907104f, 0.44999998807907104f,
    0.44999998807907104f, 0.44999998807907104f, 0.44999998807907104f,
    0.44999998807907104f};

// v1B4 113BB4B0: +1E38 initial value per SK row type (begin extension), or
// nullopt when the type has no extension (13, 17) or is not a Dione type.
std::optional<int> BeginRepeat(int type);

// 18C 113BF710: per-frame XY displacement selects the locomotion sequence.
enum class Locomotion { Idle, Walk, Run };
struct LocomotionChoice { Locomotion sequence{}; std::optional<float> framerate; };
LocomotionChoice SelectLocomotion(float deltaX, float deltaY);

// v140 landing gate: below (+1E34 + 196.85) while not rising.
bool Landed(float referenceZ, float originZ, float velocityZ);
// v140 roll stop: XY moved less than sqrt(15.49996826171875) since last frame.
bool RollStalled(float previousX, float previousY, float x, float y);
// F4 tail 113C018B: health <= max_health*0.5 (double compare) -> maxspeed 330.
bool Enraged(float health, float maximumHealth);
inline constexpr float EnragedSpeed = 330.0f;

// 113BBD80 poison burst against one live player. Z gate is the original
// truncation (float)(int)fabs(dz) < 39.37; XY radius is strict 196.85^2.
struct PoisonHit { Position velocity{}; };
std::optional<PoisonHit> PoisonBurst(const Position& ball, const Position& player,
    const Position& velocity, float kickSide, float kickUp);
// 113BC01A..113BC0A4: velocity after the hit, from the gate's dx/dy/square.
Position PoisonKnockback(float dx, float dy, float square, const Position& velocity,
    float kickSide, float kickUp);
inline constexpr float PoisonSpriteZ = 130.0f;

// 113BC9C0 types 17/18: poison-ball launch parameters relative to the host's
// attachment-0 origin and current angles. Every ball is created in order.
// dropZ stays double: the original subtracts it from a float product in double.
struct PoisonBall { float yaw{}; float speed{}; float offset{}; double dropZ{}; };
std::vector<PoisonBall> PoisonFan(float hostYaw);               // type 17
std::vector<PoisonBall> PoisonVolley(float hostYaw, int repeat); // type 18, +1E38 >= 2
// Launch origin/velocity from one ball and the yaw-only forward (11530060).
struct PoisonLaunch { Position origin{}, velocity{}; };
PoisonLaunch LaunchPoison(const Position& attachment, const PoisonBall& ball);
}
