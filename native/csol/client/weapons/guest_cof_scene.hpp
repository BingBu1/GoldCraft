// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct cl_entity_s;
namespace guest::cof::client {struct PointLight;}
namespace csol::client {
// Cold HUD_Frame map preparation; no resource preparation takes place in Draw.
void GuestCofSceneFrame() noexcept;
void DrawGuestCofOpaqueScene() noexcept;
void ClearGuestCofScene() noexcept;
// This reports an initialized map backend that has passed a real host opaque
// frame in its current resource lifetime. A refused individual draw does not
// retire that backend. It does not admit an entire weapon or portal views.
bool GuestCofPointLightsReady() noexcept;
bool GuestCofMainStudioView() noexcept;
bool GuestCofHasViewFlashRenderer() noexcept;
void DrawGuestCofViewEntity(cl_entity_s& flash, cl_entity_s& viewModel) noexcept;
guest::cof::client::PointLight* AllocateGuestCofPointLight(int key) noexcept;
}
