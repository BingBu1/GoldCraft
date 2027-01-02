// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <interface.h>

struct cl_entity_s;
struct model_s;
inline constexpr char GoldCraftRagdollJointVersion[] = "GoldCraftRagdollJoint001";

// Main-thread Studio callback. The owning ragdoll retains both halves and
// destroys the disabled constraint together with the rest of the body.
class IGoldCraftRagdollJoint : public IBaseInterface
{
public:
    virtual bool Detach(const cl_entity_s* entity, const model_s* model, int bone,
        const float* velocity) noexcept = 0;
};
