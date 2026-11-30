// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "vector.h"
#include <array>
#include <memory>
class CSOLScenarioEntityAccess;
class IRehldsServerData;

namespace csol::siren
{
inline constexpr char Model[] = "models/siren_head/siren_head.mdl";
enum Pose { Walk, Stomp, Flinch, Death, Shockwave, Sit, Crouch, CrouchDeath, Sweep, Grab, GrabMiss, PoseCount };
struct Cue { int frame{}, channel{}; const char* sound{}; };
struct Clip
{
    int sequence{}, last{}, count{}, strike{-1};
    float fps{}, travel{};
    std::array<Cue, 5> cues{};
};
struct ModelData
{
    std::array<Clip, PoseCount> clips{};
    std::array<std::array<Vector, 3>, 63> arm{};
    int armCount{}, armFirst{};
    std::array<Vector, 64> palm{};
    int palmCount{}, graspFrame{}, swallowFrame{}, palmInterval{};
    Vector armMin{}, armMax{}, hullMin{}, hullMax{}, standMin{}, standMax{};
    float clipRadius{}, clipBottom{}, clipTop{}, crouchTop{};
    int waveMessage{}, shockMessage{};
    bool shockSound{};
    IRehldsServerData* collision{};
    int healthMessage{};
};
const ModelData* CurrentModel(const std::shared_ptr<const CSOLScenarioEntityAccess>& access);
}
