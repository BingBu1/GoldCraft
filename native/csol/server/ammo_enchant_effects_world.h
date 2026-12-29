// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class Vector;

namespace csol::scenario::enchant::fx::world
{
enum class Event { Hit, Critical, Kill, Pulse, End, ProcA, ProcB, Charge, Self, Attach };

// Precache at world spawn. Round resets revoke callbacks. Existing client
// light lifetimes and rolling packet windows continue until they expire.
void Precache();
void Reset();
void Frame();
// Finish the current shot or timed-effect batch after its primary events.
// Standalone death callbacks are picked up by the next combat tick.
void FlushSounds();
void Depart(int ownerSlot) noexcept;
// Reserve the worst-case number of temporary messages before a host gib effect.
bool TrySpend(int ownerSlot, int count = 1) noexcept;

// Call only while the originating lease is current. No entity pointer or
// edict index survives this call. The destination is the point of impact.
// Living bombs use red Attach/Pulse events and yellow Critical events.
void Emit(int ownerSlot, int id, Event event, const Vector& from, const Vector& to,
    int sourceIndex = 0, int destIndex = 0, float radius = 0, float duration = 0,
    int level = 1, int branch = 0);
}
