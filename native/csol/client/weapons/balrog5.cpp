// SPDX-License-Identifier: GPL-3.0-or-later
#include "balrog_rifle_prediction.hpp"
namespace csol::client::balrog5_module
{
using Host = balrog_rifle::Prediction<5>;
constexpr int Ids[]{balrog::gun5::Id, balrog::gun5::BId};
// Original HW record +3C/+40/+5C/+60; ammo rectangle from its HUD list.
constinit const WeaponModule Module{
    .ids = Ids, .order = 69,
    .initialize = Host::Initialize, .reset = Host::Reset, .videoInit = Host::Reset,
    .receive = Host::Receive, .predict = Host::Predict, .diagnostics = Host::Diagnostics,
    .ammoKind = hud_style::AmmoKind::Magazine,
    .ammoSprite = "sprites/csol/640hud2.spr", .ammoRect = {221,245,24,48},
    .crosshair = {4,3,140,3},
    .crosshairShot = +[] { const bool result = Host::shot; Host::shot = false; return result; },
    .predictedClip = +[] { return Host::clip; }, .predictedReserve = +[] { return Host::reserve; }};
const WeaponModuleRegistration Registration{Module};
}
