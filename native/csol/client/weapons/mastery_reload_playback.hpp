// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::client
{
// A rate belongs to one invocation of a sequence. SendWeaponAnim can
// restart the same sequence, so model and sequence alone cannot own it.
class MasteryReloadPlayback
{
public:
    void Begin(int modelIndex, int sequence, float timeScale)
    {
        *this = {};
        if (modelIndex <= 0 || timeScale == 1.0f) return;
        modelIndex_ = modelIndex;
        sequence_ = sequence;
        rate_ = 1.0f / timeScale;
    }

    bool Active() const { return modelIndex_ != 0; }

    float Rate(int modelIndex, int sequence, float start)
    {
        if (modelIndex != modelIndex_ || sequence != sequence_ || (started_ && start != start_))
        {
            *this = {};
            return 1.0f;
        }
        started_ = true;
        start_ = start;
        return rate_;
    }

private:
    int modelIndex_{};
    int sequence_{};
    float rate_{1.0f};
    float start_{};
    bool started_{};
};
}
