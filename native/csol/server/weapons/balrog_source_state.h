// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../weapons/balrog_prediction.hpp"
class CBasePlayer;

// Implemented for the current ordinary scenario profile only. Other modes
// need their own original event/deadline producer; they remain unavailable.
std::optional<csol::balrog::PlayerConditions> CSOL_BalrogPlayerConditions();
