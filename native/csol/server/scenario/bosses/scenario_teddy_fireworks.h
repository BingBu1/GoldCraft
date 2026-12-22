// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include "ehandle.h"

class CCSOLScenarioRuntime;
namespace csol::scenario { struct ConfigError; }

bool CSOL_TeddyGiftFireworks(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const EHANDLE& gift, csol::scenario::ConfigError& error);
