// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct event_args_s;

namespace csol::client
{
// Only brush impacts belong to the caller's effects counter.
unsigned PlayPenetratingBrushEffects(const event_args_s& args, bool local, const float* forward, const float* right,
    const float* up, float distance, int count, int power, float penetrationDistance);
}
