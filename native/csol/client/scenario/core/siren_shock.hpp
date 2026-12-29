// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
struct ref_params_s;
struct client_data_s;

namespace csol::client
{
void InitializeSirenShock();
void ResetSirenShock();
void ClearSirenShockImpact();
void ReleaseSirenShockVideo();
void PrepareSirenShockVideo();
void PaintSirenShock();
void SirenShockView(ref_params_s& view);
void SirenShockFov(client_data_s& data);
void SirenShockDiagnostics(std::ostream& out);
}
