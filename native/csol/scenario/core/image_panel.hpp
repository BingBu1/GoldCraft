// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::scenario_hud
{
struct ImageRect { int x{},y{},width{},height{}; };
// The input rectangle is the ImagePanel's SetBounds (029C7A90 -> 02C838E0).
// 029C2320 sets the CSO ImagePanel key "fitToPanel" (+0xD0, ApplySettings
// 02C8DC20), so PaintBackground 02C8E440 draws the image at the 02C8DE70 rect:
// aspect-preserving min(panel/image) scale, truncated, centered by *0.5f.
// Returns a rect in the same coordinates as panel; empty if any size <= 0.
inline ImageRect FitImageRect(const ImageRect& panel,int imageWidth,int imageHeight)
{
    if(imageWidth<=0||imageHeight<=0||panel.width<=0||panel.height<=0)return {panel.x,panel.y,0,0};
    // 02C8DE70: float32 divss/minss/mulss, cvttss2si, centering *0.5f.
    const float horizontal=float(panel.width)/float(imageWidth),vertical=float(panel.height)/float(imageHeight);
    const float scale=vertical<horizontal?vertical:horizontal;
    const int width=int(float(imageWidth)*scale),height=int(float(imageHeight)*scale);
    return {panel.x+int(float(panel.width-width)*.5f),panel.y+int(float(panel.height-height)*.5f),width,height};
}
}
