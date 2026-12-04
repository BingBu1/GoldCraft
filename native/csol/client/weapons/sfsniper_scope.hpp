// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace csol::client {
bool PrepareSfsniperScope();
void ResetSfsniperScope();
void AdvanceSfsniperScope(float realTime);
void HideSfsniperScope();
bool DrawSfsniperScope(int width,int height,bool target,float gameTime);
}
