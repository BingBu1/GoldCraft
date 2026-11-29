// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>

namespace csol::client
{
void InitializeSirenWave();
void ResetSirenWave();
void DrawSirenWave();
void SirenWaveDiagnostics(std::ostream& out);
}
