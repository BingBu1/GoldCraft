// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "siren_model.h"
#include "siren_head.h"
#include "../core/scenario_playerclip_models.h"
#include "../../../scenario/custom/siren_health.hpp"
#include "../../../scenario/custom/siren_wave.hpp"
#include "../../../scenario/custom/siren_shock.hpp"
#include "../core/scenario_entity_access.h"
#include "../core/scenario_session.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <string_view>

namespace csol::siren
{
namespace
{
constexpr std::array Labels{"walk", "stomp", "flinch", "death", "shockwave", "sit_down",
    "crouch_walk", "crouch_death", "crouch_attack", "grab_eat", "grab_miss"};
static_assert(Labels.size() == PoseCount);
constexpr std::array Sounds{"siren_head/step_left.wav", "siren_head/step_right.wav",
    "siren_head/stomp_load.wav", "siren_head/stomp_hit.wav", "siren_head/flinch.wav",
    "siren_head/death_voice.wav", "siren_head/death_rundown.wav", "siren_head/death_brace.wav",
    "siren_head/death_fall.wav", "siren_head/death_horn.wav", "siren_head/inhale.wav", "siren_head/shockwave.wav"};
ModelData model;
std::weak_ptr<const CSOLScenarioEntityAccess> owner;
struct HealthRecipient
{
    EHANDLE player;
    std::uint64_t lease{};
    csol::siren_health::Health value;
};
std::array<HealthRecipient, 33> recipients{};
void ResetSirenHealthRecipients() { recipients = {}; }

template<class T>
const T* Table(const byte* file, int size, int offset, int count)
{
    if (offset < int(sizeof(studiohdr_t)) || offset > size || count <= 0 ||
        size_t(count) > size_t(size - offset) / sizeof(T)) return nullptr;
    return reinterpret_cast<const T*>(file + offset);
}

bool ReadArm(ModelData& out, int frame, std::string_view text)
{
    const int slot = out.armCount ? out.armCount + 1 : 0;
    if (slot >= int(out.arm.size())) return false;
    if (slot && frame != out.armFirst + slot / 2) return false;
    if (!slot) out.armFirst = frame;
    const char* at = text.data();
    const char* end = at + text.size();
    for (int point = 0; point < 3; ++point)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            while (at != end && *at == ' ') ++at;
            int value{};
            const auto result = std::from_chars(at, end, value);
            if (result.ec != std::errc{} || value < -2048 || value > 2048) return false;
            at = result.ptr;
            out.arm[slot][point][axis] = float(value);
            if (!slot && !point) out.armMin[axis] = out.armMax[axis] = float(value);
            else
            {
                out.armMin[axis] = std::min(out.armMin[axis], float(value));
                out.armMax[axis] = std::max(out.armMax[axis], float(value));
            }
        }
        if (slot) out.arm[slot-1][point] = (out.arm[slot-2][point] + out.arm[slot][point]) * .5f;
    }
    out.armCount = slot + 1;
    return at == end;
}


bool ReadPalm(ModelData& out, int frame, std::string_view text)
{
    if (out.palmCount >= int(out.palm.size())) return false;
    if (!out.palmCount) out.graspFrame = frame;
    else if (out.palmCount == 1) out.palmInterval = frame - out.graspFrame;
    if (out.palmCount && (out.palmInterval < 1 || out.palmInterval > 8 ||
        frame != out.graspFrame + out.palmCount*out.palmInterval)) return false;
    const char* at = text.data();
    const char* end = at + text.size();
    auto& point = out.palm[out.palmCount];
    for (int axis = 0; axis < 3; ++axis)
    {
        while (at != end && *at == ' ') ++at;
        int value{};
        auto result = std::from_chars(at,end,value);
        if (result.ec != std::errc{} || value < -2048 || value > 2048) return false;
        at = result.ptr;
        point[axis] = float(value);
    }
    if (at != end) return false;
    ++out.palmCount;
    out.swallowFrame = frame;
    return true;
}

bool Read(const byte* file, int size, ModelData& out, bool& waveHorns)
{
    if (!file || size < int(sizeof(studiohdr_t))) return false;
    const auto& hdr = *reinterpret_cast<const studiohdr_t*>(file);
    if (hdr.id != 0x54534449 || hdr.version != 10 || hdr.length != size ||
        (hdr.numseq < Grab || hdr.numseq > PoseCount)) return false;
    const auto* horns = Table<mstudioattachment_t>(file, size, hdr.attachmentindex, hdr.numattachments);
    waveHorns = horns && hdr.numattachments == 2 &&
        !std::strncmp(horns[0].name, "siren_left", sizeof horns[0].name) &&
        !std::strncmp(horns[1].name, "siren_right", sizeof horns[1].name) &&
        horns[0].bone >= 0 && horns[0].bone < hdr.numbones && horns[1].bone >= 0 && horns[1].bone < hdr.numbones;
    out.hullMin = hdr.min;
    out.hullMax = hdr.max;
    if (!std::isfinite(out.hullMin.LengthSquared()) || !std::isfinite(out.hullMax.LengthSquared())) return false;
    const auto* seqs = Table<mstudioseqdesc_t>(file, size, hdr.seqindex, hdr.numseq);
    if (!seqs) return false;
    std::array<bool, Sounds.size()> seen{};
    for (int p = 0; p < hdr.numseq; ++p)
    {
        const auto* s = std::find_if(seqs, seqs + hdr.numseq, [&](const auto& v)
            { return std::strncmp(v.label, Labels[p], sizeof v.label) == 0; });
        if (s == seqs + hdr.numseq || !(s->fps > 0 && s->fps <= 120) || s->numframes < 2 ||
            s->numframes > 4096 || s->numevents < 0 || s->numevents > 64 ||
            bool(s->flags & STUDIO_LOOPING) != (p == Walk || p == Crouch) ||
            !std::isfinite(s->bbmin.LengthSquared()) || !std::isfinite(s->bbmax.LengthSquared())) return false;
        auto& clip = out.clips[p];
        clip.sequence = int(s - seqs);
        clip.last = s->numframes - 1;
        clip.fps = s->fps;
        clip.travel = s->linearmovement.x;
        if (!std::isfinite(clip.travel) || ((p == Walk || p == Crouch) && clip.travel <= 0)) return false;
        const auto* events = Table<mstudioevent_t>(file, size, s->eventindex, s->numevents);
        if (s->numevents && !events) return false;
        for (int i = 0; i < s->numevents; ++i)
        {
            const auto& e = events[i];
            const char* end = static_cast<const char*>(std::memchr(e.options, 0, sizeof e.options));
            if (!end || e.frame < 0 || e.frame > clip.last || (i && e.frame < events[i-1].frame)) return false;
            const std::string_view text(e.options, size_t(end-e.options));
            if (p == Grab && e.event == 5)
            {
                if (!ReadPalm(out,e.frame,text)) return false;
                continue;
            }
            if (p == Sweep && e.event == 4)
            {
                if (!ReadArm(out, e.frame, text)) return false;
                continue;
            }
            if (p == Shockwave && e.event == 3 && text == "siren_shockwave" && clip.strike < 0)
            {
                clip.strike = e.frame;
                continue;
            }
            if ((e.event != 1004 && e.event != 1008) || clip.count == int(clip.cues.size())) return false;
            const auto sound = std::find(Sounds.begin(), Sounds.end(), text);
            if (sound == Sounds.end()) return false;
            seen[sound - Sounds.begin()] = true;
            clip.cues[clip.count++] = {e.frame, e.event == 1008 ? CHAN_VOICE : CHAN_BODY, *sound};
            if (p == Stomp && text == "siren_head/stomp_hit.wav") clip.strike = e.frame;
        }
        const float x = std::max(std::abs(s->bbmin.x), std::abs(s->bbmax.x));
        const float y = std::max(std::abs(s->bbmin.y), std::abs(s->bbmax.y));
        out.clipRadius = std::max(out.clipRadius, std::hypot(x, y) + 2);
        out.clipBottom = std::min(out.clipBottom, s->bbmin.z - 2);
        out.clipTop = std::max(out.clipTop, s->bbmax.z + 2);
        if (p == Crouch) out.crouchTop = s->bbmax.z;
        if (p == Walk)
            for (int axis = 0; axis < 3; ++axis)
            {
                out.standMin[axis] = std::min(out.standMin[axis], s->bbmin[axis]);
                out.standMax[axis] = std::max(out.standMax[axis], s->bbmax[axis]);
            }
    }
    return (hdr.numseq == Grab || (out.palmCount >= 2 && out.graspFrame > 0 &&
            out.swallowFrame < out.clips[Grab].last)) && out.armCount >= 3 && out.clips[Stomp].strike >= 0 && out.clips[Shockwave].strike >= 0 &&
        out.standMax.z > 72 && out.standMax.z <= 1024 &&
        out.standMax.y > out.standMin.y && out.standMax.y-out.standMin.y <= 1024 &&
        std::all_of(seen.begin(), seen.end(), [](bool v) { return v; });
}
}
const ModelData* CurrentModel(const std::shared_ptr<const CSOLScenarioEntityAccess>& access)
{
    return access && access->Allowed() && owner.lock() == access ? &model : nullptr;
}
}

void CSOL_PrecacheSirenHead(const std::shared_ptr<const CSOLScenarioEntityAccess>& access)
{
    using namespace csol::siren;
    owner.reset();
    ResetSirenHealthRecipients();
    if (!access || !access->Allowed() || !g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile ||
        !g_engfuncs.pfnGetFileSize || !g_engfuncs.pfnPrecacheSound || !g_engfuncs.pfnPrecacheModel) return;
    int size{};
    byte* file = LOAD_FILE_FOR_ME(const_cast<char*>(Model), &size);
    ModelData candidate{};
    bool waveHorns{};
    const bool valid = Read(file, size, candidate, waveHorns);
    if (file) FREE_FILE(file);
    if (!access->Allowed()) return;
    if (!valid) { ALERT(at_console, "[Special Infected] Siren Head model is unavailable or incompatible.\n"); return; }
    for (const char* sample : Sounds)
    {
        const auto path = std::string("sound/") + sample;
        const int bytes = GET_FILE_SIZE(path.c_str());
        if (!access->Allowed()) return;
        if (bytes <= 0) { ALERT(at_console, "[Special Infected] missing %s\n", path.c_str()); return; }
    }
    if (PRECACHE_MODEL(Model) <= 0 || !access->Allowed()) return;
    for (const char* sample : Sounds)
        if (PRECACHE_SOUND(sample) <= 0 || !access->Allowed()) return;
    csol::siren_wave::LocalOutline();
    if (waveHorns && g_engfuncs.pfnGetAttachment && g_engfuncs.pfnRegUserMsg &&
        GET_FILE_SIZE(csol::siren_wave::Sprite) > 0 && access->Allowed() &&
        PRECACHE_MODEL(csol::siren_wave::Sprite) > 0 && access->Allowed())
        candidate.waveMessage = std::max(0, REG_USER_MSG(csol::siren_wave::Message, csol::siren_wave::MessageBytes));
    if (!access->Allowed()) return;
    if (!candidate.waveMessage)
        ALERT(at_console,"[Special Infected] Siren Head wave visuals unavailable (horns, sprite or message).\n");
    namespace shock = csol::siren_shock;
    if (g_engfuncs.pfnRegUserMsg)
        candidate.shockMessage = std::max(0, REG_USER_MSG(shock::Message, sizeof(shock::Wire)));
    if (!access->Allowed()) return;
    if (candidate.shockMessage && GET_FILE_SIZE(shock::RingFile) > 0 && access->Allowed())
        candidate.shockSound = PRECACHE_SOUND(shock::Ring) > 0;
    if (!access->Allowed()) return;
    if (!candidate.shockMessage || !candidate.shockSound)
        ALERT(at_console, "[Special Infected] Siren shock feedback: message=%d ring=%d\n",
              candidate.shockMessage, int(candidate.shockSound));
    candidate.collision = CSOL_ScenarioCollisionSource();
    if (!candidate.collision) return;
    if (g_engfuncs.pfnRegUserMsg)
        candidate.healthMessage = REG_USER_MSG(csol::siren_health::Message, csol::siren_health::Bytes);
    if (!access->Allowed()) return;
    model = std::move(candidate);
    owner = access;
}

void CSOL_UpdateSirenHealth(CCSOLScenarioSession& session, CBasePlayer& player, bool force)
{
    using namespace csol::siren;
    const auto& access = session.Map().EntityAccess();
    const auto* data = CurrentModel(access);
    if (!data || data->healthMessage <= 0 || (player.pev->flags & (FL_FAKECLIENT | FL_PROXY))) return;
    const EHANDLE handle(&player);
    const int slot = player.entindex();
    if (!access->Allowed() || handle.Get<CBasePlayer>() != &player || slot < 1 || slot >= int(recipients.size())) return;
    auto& pool = session.Monsters();
    const auto* monster = pool.At(pool.SpecialSlot(CSOLSpecialKind::SirenHead));
    csol::siren_health::Health value{};
    std::uint64_t lease{};
    if (session.Map().State() == CSOLScenarioMapState::RoundActive && monster &&
        pool.Borrowed(*monster) && !(monster->pev->flags & FL_KILLME) && monster->pev->deadflag == DEAD_NO &&
        monster->pev->takedamage != DAMAGE_NO && monster->pev->health > 0 && monster->pev->max_health > 0)
    {
        value.maximum = int(std::ceil(monster->pev->max_health));
        value.current = std::min(value.maximum, int(std::ceil(monster->pev->health)));
        lease = pool.Lease(*monster);
    }
    auto& last = recipients[slot];
    if (!force && last.lease == lease && last.value == value && last.player.Get() == handle.Get()) return;
    last = {handle, lease, value};
    MESSAGE_BEGIN(MSG_ONE, data->healthMessage, nullptr, player.pev);
    WRITE_LONG(value.current);
    WRITE_LONG(value.maximum);
    MESSAGE_END();
}

bool CSOL_SirenHeadReady()
{
    const auto access = csol::siren::owner.lock();
    return access && access->Allowed();
}
