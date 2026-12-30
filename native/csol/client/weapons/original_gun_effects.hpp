// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct event_args_s;
namespace csol::client {
void PlayLightGunSmoke(float* origin, const float* forward, const float* velocity);
unsigned PlayLightBulletImpacts(const event_args_s& args, bool local, const float* forward,
    const float* right, const float* up, int power, float range, int count);
// Returns whether this event fired the currently presented local viewmodel.
bool PlayBalrog1FireEvent(event_args_s* args);
bool PlayBalrog3FireEvent(event_args_s* args);
bool PlayBalrog5FireEvent(event_args_s* args);
bool PlayBalrog7FireEvent(event_args_s* args);
bool PlayChainsawTrace(event_args_s* args);
bool PlaySfsniperFireEvent(event_args_s* args);
}
