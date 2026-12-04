// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <string_view>
#include <optional>

namespace csol
{
// CSOL HUD_StudioEvent '#' branch / engine R_MuzzleFlash2, independent of bindSpr.
struct SpriteEvent
{
	int Resource = 2, Alternate = 0, Attachment = 0, Follow = -1;
	float Scale = .2f;
	double FPS = 20, Life = .01;
	int Rotation = 0;
	bool RandomFrame = true, Animate = false, Loop = false, Overlay = false;
	bool Alpha = false, HandFlip = false, SequenceOnly = false;
	std::string Notices;
	std::string ResourceName() const;
	double Duration(int frames) const;
};
// CSOL and stock CS provide distinct sprites for muzzle flash 3.
inline constexpr char Balrog7MuzzleFlash[] = "sprites/csol/balrog7/muzzleflash3.spr";
inline constexpr char Janus1MuzzleFlash[] = "sprites/csol/janus1/muzzleflash2.spr";
std::string StudioFlashResource(std::string_view model, int index);
std::optional<SpriteEvent> ParseSpriteEvent(int id, std::string_view options);
}
