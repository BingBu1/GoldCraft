// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/custom/ammo_enchant.hpp"
#include <iosfwd>

struct cl_entity_s;
struct clientdata_s;
struct model_s;
struct MetaRendererStudioEnchant;

namespace csol::client
{
struct EnchantHudView
{
    int active{};
    scenario::enchant::Slot slot{};
    scenario::enchant::Hud hud{};
    int tip{};
    bool observing{};
    float tipRemaining{};
    int feedback{};
    float feedbackRemaining{};
    int previewId{};
    float previewTime{};
    scenario::enchant::Style previewStyle{};
    bool previewEnabled{};
};

EnchantHudView AmmoEnchantHud() noexcept;
void InitializeAmmoEnchant() noexcept;
void AmmoEnchantVideoInit() noexcept;
void ResetAmmoEnchant() noexcept;
void ShutdownAmmoEnchant() noexcept;
void AmmoEnchantFrame() noexcept;
void AmmoEnchantInput(bool pressing) noexcept;
void ReadLocalAmmoEnchant(const clientdata_s* data) noexcept;
void AmmoEnchantDiagnostics(std::ostream& out);

// The view model can be substituted for custom hands during StudioDrawModel.
// Compare its original identity to the server snapshot before permitting it.
class AmmoEnchantViewScope
{
public:
    explicit AmmoEnchantViewScope(const cl_entity_s* view) noexcept;
    ~AmmoEnchantViewScope();
    AmmoEnchantViewScope(const AmmoEnchantViewScope&) = delete;
    AmmoEnchantViewScope& operator=(const AmmoEnchantViewScope&) = delete;
private:
    const model_s* previous_;
};

inline bool ammoEnchantVisible{};
const MetaRendererStudioEnchant* AmmoEnchantForModel(const cl_entity_s* entity, const model_s* model) noexcept;
void RecordEnchantMaterial(bool drawn, bool arm) noexcept;
}
