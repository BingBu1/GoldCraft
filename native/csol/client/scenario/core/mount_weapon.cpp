// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../user_message_chain.hpp"
#include "../../command_chain.hpp"
#include "mount_weapon.hpp"
#include "../../../weapons/mountgun.hpp"
#include <usercmd.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <ostream>

#pragma clang fp contract(off)

namespace csol::client
{
namespace
{
namespace mg = csol::mountgun;
// Client record 03ED2454 + index * 0x298: +0 seated, +4 value (always 1 from
// the server), +8..+14 the four limits. Index 0 is never addressed.
struct Seat
{
    bool seated{};
    int value{};
    mg::ViewLimits limits;
};
std::array<Seat, 33> seats;
pfnUserMsgHook previousMessage{}, previousInit{};
xcommand_t previousForward{}, previousBack{}, previousLeft{}, previousRight{},
    previousJump{}, previousDuck{}, previousUse{};
std::uint64_t mounts{}, dismounts{}, clamps{}, blocked{}, dismountCommands{};

int LocalIndex()
{
    const auto* local = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    return local && local->index > 0 && local->index < static_cast<int>(seats.size()) ? local->index : 0;
}
bool Seated()
{
    const int index = LocalIndex();
    return index && seats[static_cast<std::size_t>(index)].seated;
}
std::int16_t Short(const unsigned char* bytes) { return static_cast<std::int16_t>(bytes[0] | (bytes[1] << 8)); }

int Receive(const char* name, int size, void* data)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    if (!bytes || size < 2 || (bytes[0] != mg::MountMessage && bytes[0] != mg::DismountMessage))
        return previousMessage ? previousMessage(name, size, data) : 1;
    const int index = bytes[1];
    if (index < 1 || index >= static_cast<int>(seats.size())) return 1;
    auto& seat = seats[static_cast<std::size_t>(index)];
    if (bytes[0] == mg::DismountMessage)
    {
        // 02812314: seated = 0 and cl_entity+0xF84 = 0.
        if (size != 2) return 1;
        seat.seated = false;
        ++dismounts;
        return 1;
    }
    // 0281228C: seated, four limits, then the value (also cl_entity+0xF84).
    if (size != 12) return 1;
    seat.seated = true;
    seat.limits = {Short(bytes + 2), Short(bytes + 4), Short(bytes + 6), Short(bytes + 8)};
    seat.value = Short(bytes + 10);
    ++mounts;
    // 028122F5: the local player releases a held duck.
    if (index == LocalIndex() && engine.pfnClientCmd) engine.pfnClientCmd(const_cast<char*>("-duck"));
    return 1;
}
int Init(const char* name, int size, void* data)
{
    ResetMountWeapon();
    return previousInit ? previousInit(name, size, data) : 1;
}

// 02A979F0 +back, 02A97BD0 +forward, 02A97DE0 +moveleft, 02A97E70 +moveright,
// 02A97CA0 +jump, 02A97B20 +duck: the key-down is ignored while seated.
template <xcommand_t* Previous> void Movement()
{
    if (Seated()) { ++blocked; return; }
    if (*Previous) (*Previous)();
}
// 02A98110 +use: while seated, "dismount" replaces the key-down. The
// original passes it to ClientCmd (engine +20); the host sends it with
// ServerCmd like every other host-to-server command, so it does not depend
// on the local command buffer forwarding an unregistered command name.
void Use()
{
    if (Seated())
    {
        ++dismountCommands;
        if (engine.pfnServerCmd) engine.pfnServerCmd(const_cast<char*>("dismount\n"));
        return;
    }
    if (previousUse) previousUse();
}
}

void InitializeMountWeapon()
{
    InstallChainedUserMessage("MPToCL", Receive, previousMessage);
    InstallChainedUserMessage("InitHUD", Init, previousInit);
    InstallChainedCommand("+forward", Movement<&previousForward>, previousForward);
    InstallChainedCommand("+back", Movement<&previousBack>, previousBack);
    InstallChainedCommand("+moveleft", Movement<&previousLeft>, previousLeft);
    InstallChainedCommand("+moveright", Movement<&previousRight>, previousRight);
    InstallChainedCommand("+jump", Movement<&previousJump>, previousJump);
    InstallChainedCommand("+duck", Movement<&previousDuck>, previousDuck);
    InstallChainedCommand("+use", Use, previousUse);
}

void ResetMountWeapon() { seats = {}; }

void MountWeaponCreateMove(usercmd_s* command, int active)
{
    // Host placement: the original clamps inside IN_MouseMove before
    // SetViewAngles; here the same clamp runs after the stock CreateMove,
    // whose CL_AdjustAngles already keeps yaw in [0,360).
    if (!command || !active || !engine.GetViewAngles || !engine.SetViewAngles) return;
    const int index = LocalIndex();
    if (!index || !seats[static_cast<std::size_t>(index)].seated) return;
    float angles[3]{};
    engine.GetViewAngles(angles);
    if (!std::isfinite(angles[0]) || !std::isfinite(angles[1])) return;
    const float pitch = angles[0], yaw = angles[1];
    mg::ClampView(seats[static_cast<std::size_t>(index)].limits, angles[0], angles[1]);
    if (angles[0] == pitch && angles[1] == yaw) return;
    ++clamps;
    engine.SetViewAngles(angles);
    command->viewangles[0] = angles[0];
    command->viewangles[1] = angles[1];
}

void MountWeaponDiagnostics(std::ostream& out)
{
    // The HUD report is callable from GameUI before the engine allocates
    // its entity array. A non-null local entity offset is not a player.
    const char* level = engine.pfnGetLevelName ? engine.pfnGetLevelName() : nullptr;
    const int index = level && *level ? LocalIndex() : 0;
    out << "mountWeapon mounts=" << mounts << " dismounts=" << dismounts << " clamps=" << clamps
        << " blocked=" << blocked << " dismountCommands=" << dismountCommands
        << " localSeated=" << (index && seats[static_cast<std::size_t>(index)].seated) << '\n';
}
}
