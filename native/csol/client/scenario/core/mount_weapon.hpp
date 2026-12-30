// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>

struct usercmd_s;

namespace csol::client
{
// mount_weapon seat state (client f4145136): MPToCL 73/74 0281228C/02812314,
// IN_MouseMove clamp 02A10B3E, key handlers 02A979F0..02A98110.
void InitializeMountWeapon();
void ResetMountWeapon();
void MountWeaponCreateMove(usercmd_s* command, int active);
void MountWeaponDiagnostics(std::ostream& out);
}
