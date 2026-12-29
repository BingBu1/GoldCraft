// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "phase_snapshot.hpp"
#include "../bosses/damage_meter.hpp"
#include <algorithm>
#include <cmath>

namespace csol::scenario::custom
{
struct StaminaHudLayout{int x{},y{},width{},height{},padding{},barHeight{},fontHeight{},kickY{};};
inline StaminaHudLayout StaminaLayout(int width,int height,float hudScale=1) noexcept
{
    if(width<320||height<240||width>16384||height>16384)return {};
    const float scale=std::clamp(float(height)/768.f,.8f,2.f);
    const int padding=std::max(6,int(9*scale));
    if(!std::isfinite(hudScale)||hudScale<=0)hudScale=1;
    const float occupiedScale=std::min(std::min(float(width)/640,float(height)/360),std::clamp(hudScale,.5f,2.f));
    const int h=int(46*scale),kickY=height-padding-26;
    int x=width/2+165+padding;
    // User's arrows place the stamina bar along the bottom at its existing
    // right-offset anchor. Leave room for the native secondary-ammo glyphs.
    int w=std::min(int(280*scale),int(width-280*occupiedScale)-padding-x);
    int y=height-padding-h;
    if(w<int(180*scale))
    {
        // A narrow viewport or enlarged original HUD cannot fit both rows
        // along one bottom edge. Keep the stamina panel above its weapon card.
        w=std::min(width-2*padding,int(280*scale));x=width-padding-w;
        y=std::min(int(height-149*occupiedScale),height-188)-padding-h;
    }
    if(w<1||y<padding)return {};
    return {x,y,w,h,padding,std::max(5,int(8*scale)),std::clamp(int(14*scale+1)/2*2,12,28),kickY};
}

// The stamina panel grows upwards for a second line. Use the actual painted
// top, including that inset, so the XP line can never cover the sprint hint.
struct ActionHudRect
{
    int x{}, y{}, width{}, height{};
    constexpr int Right() const noexcept { return x + width; }
    constexpr int Bottom() const noexcept { return y + height; }
};
struct EnchantHudLayout { ActionHudRect card, tip; };

inline EnchantHudLayout EnchantLayout(int width, int height, const StaminaHudLayout& stamina,
    int staminaTop, int cardHeight, int tipWidth, int tipHeight, bool ranking) noexcept
{
    EnchantHudLayout result;
    if (!stamina.width || !stamina.height || width < 320 || height < 240) return result;
    const int gap = std::max(3, stamina.padding / 2);
    const auto phase = PhaseLayout(width, height);
    // The main boss, ability labels, and the secondary siren gauge all fit
    // above this baseline (see PaintSiren and PaintAbilities).
    const int header = std::max(83 + 4, height * 170 / 768) + 28;
    const int safeTop = std::max(header, phase.y + phase.height) + gap;
    // Outside the siren bar there is also room between the score header
    // and buy hint on short 16:9 screens (e.g. 640x360).
    const int leftTop = std::max({83, height * 165 / 768, 11 + height * 106 / 768}) + gap;
    const int sirenLeft = (width - std::clamp(width / 4, 180, 340)) / 2;
    const int middle = width / 2;
    const int raisedSkill = height - 261;
    const int rankLeft = width - damage_meter::Width;
    const int rankBottom = damage_meter::Top + 195;

    auto& card = result.card;
    if (cardHeight > 0)
    {
        card = {stamina.x, staminaTop - gap - cardHeight, stamina.width, cardHeight};
        // At 640x480 the active rank board can occupy the right column.
        if (ranking && card.Right() + gap > rankLeft && card.y < rankBottom + gap &&
            card.Bottom() + gap > damage_meter::Top)
            card.x = rankLeft - gap - card.width;
        if (card.x < middle + 39 + gap)
            card.y = std::min(card.y, raisedSkill - gap - cardHeight);
        if (card.y < safeTop || card.x < gap)
        {
            // Very short viewports cannot stack all three right-hand panels.
            // Keep the middle free for the skill and the buy-zone strip.
            card.x = middle - 38 - gap - card.width;
            card.y = safeTop;
            if (card.Bottom() + gap > height - 188)
            {
                card.x = gap;
                card.y = leftTop;
                if (card.Right() + gap > sirenLeft) card = {};
            }
            if (card.x < gap || card.Bottom() + gap > height - 188) card = {};
        }
    }
    if (tipWidth <= 0 || tipHeight <= 0 || tipWidth > width - 2 * gap) return result;
    // Leave space for both phase notifications on normal-height screens.
    const int preferred = std::max(height * 3 / 10, phase.y + phase.height +
        2 * (phase.fontHeight + 2 * phase.padding) + phase.padding);
    const int left = (width - tipWidth) / 2;
    int bottom = raisedSkill - gap;
    if (card.width && left < card.Right() + gap && left + tipWidth + gap > card.x)
        bottom = std::min(bottom, card.y - gap);
    if (safeTop + tipHeight <= bottom)
        result.tip = {left, std::clamp(preferred, safeTop, bottom - tipHeight), tipWidth, tipHeight};
    else
    {
        // At 360p the raised skill may already occupy the upper middle.
        // Prefer a left-side notice to painting over either live status.
        const int x = sirenLeft - gap - tipWidth;
        int y = leftTop;
        if (card.width && x < card.Right() + gap && x + tipWidth + gap > card.x &&
            y + tipHeight + gap > card.y) y = card.Bottom() + gap;
        if (x >= gap && y + tipHeight + gap <= height - 188)
            result.tip = {x, y, tipWidth, tipHeight};
    }
    return result;
}
}
