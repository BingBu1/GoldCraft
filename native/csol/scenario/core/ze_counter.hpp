// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// ze_counter client panel (CSO CZBECounterUI). Evidence: current x64 client
// 0c71f6dc… (docs/2026-11-13_实现-致命陷阱接入补完-report.md):
// - MPToCL case 65 (1811B1CA0) reads string label + short count and calls
//   1813A9BD0(viewport, label, count): panel = viewport+760, label+480 SetText,
//   count+488 SetText(sprintf "%d"), +496 = HUD time.
// - ctor 18138CD20: ImagePanel "resource/Fun/ZBEscape/CountdownBg" (scaled)
//   at (0,0,128,128); title Label font "Age", centred, (11,17,106,34);
//   count Label font "ResultBig", centred, (11,65,106,42); both coloured
//   0xFF3CC8FF = RGBA(255,200,60,255).
// - 18139DC90: SetBounds(13, mode in {15,17,48,59} ? 23 : 253, 128, 128);
//   time = 0. Scenario is mode 15.
// - viewport think 181399CC0: SetVisible(time <= updated + 1.0 + 0.5).
namespace csol::scenario::ze_counter
{
inline constexpr int Message = 65;
inline constexpr char Background[] = "resource/Fun/ZBEscape/countdownbg.tga";
inline constexpr char SchemePath[] = "resource/csol/zecounter/v1/ZeCounterScheme.res";
inline constexpr char SchemeTag[] = "CSOLZeCounterV1";
inline constexpr char RevisionKey[] = "CSOLZeCounterRevision";
inline constexpr char TitleFont[] = "Age";
inline constexpr char CountFont[] = "ResultBig";
struct Box { int x, y, w, h; };
inline constexpr Box Panel{13, 23, 128, 128};
inline constexpr Box Title{11, 17, 106, 34};
inline constexpr Box Count{11, 65, 106, 42};
inline constexpr unsigned char Color[4]{255, 200, 60, 255};
inline constexpr float VisibleSeconds = 1.0f + 0.5f;

constexpr bool Visible(bool shown, float updated, float now)
{
    return shown && now <= updated + 1.0f + 0.5f;
}
// Label centred in its box (vgui Label alignment 4 = a_center).
constexpr int Centered(int origin, int extent, int size) { return origin + (extent - size) / 2; }
}
