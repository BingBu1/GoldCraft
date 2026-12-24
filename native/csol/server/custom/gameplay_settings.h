// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../scenario/custom/settings.hpp"
#include "../../scenario/custom/phase.hpp"
#include "../../scenario/custom/night_lighting.hpp"
#include "../../scenario/custom/monster_buff.hpp"
#include "../../scenario/custom/monster_population.hpp"

namespace csol::scenario { struct MonsterType; }
enum class CSOLZombieGibKill : std::uint8_t;

void CSOL_InitGameplaySettings();
void CSOL_PollGameplaySettings();
void CSOL_UpdateGameplayBodyStains() noexcept;
void CSOL_ShutdownGameplaySettings();
bool CSOL_CustomFeatureEnabled(csol::scenario::custom::Feature feature);
int CSOL_ReadZombieGibChance(CSOLZombieGibKill kill);
std::array<int, 2> CSOL_ReadCofStartReserveRange();
std::optional<int> CSOL_ReadAmmoRefillPrice();
int CSOL_ReadNightEquipmentPrice(bool lantern);
std::array<int, 2> CSOL_ReadLootCoinRange(unsigned difficulty);
csol::scenario::custom::SnapshotPtr CSOL_CustomSettings();
int CSOL_LimitZombieKillMoney(const csol::scenario::MonsterType& victim, int amount, std::uint16_t difficulty);
bool CSOL_ReadTimeCycleControls(csol::scenario::custom::TimeCycleControls& output);
bool CSOL_ReadNightLightingControls(csol::scenario::custom::NightLightingConfig& output);
csol::scenario::custom::MonsterPhaseBuff CSOL_ReadMonsterPhaseBuff(csol::scenario::custom::Phase phase);
std::optional<csol::scenario::custom::MonsterPopulationControls> CSOL_ReadMonsterPopulation(
    csol::scenario::custom::Phase phase);
