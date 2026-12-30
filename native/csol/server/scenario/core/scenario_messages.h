// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

struct edict_s;
struct CSOLDamageNumber;
bool CSOLWriteGuardedDamageNumber(int messageId, edict_s* recipient, CSOLDamageNumber message);
struct CSOLMonsterEffectGuard;
struct CSOLZombieGibModels;
namespace csol::scenario { struct ConfigError; }
namespace csol::abilities { struct Snapshot; }
namespace csol::oberon_hint { struct Event; }
namespace csol::frozen_death { struct IceEvent; }
namespace csol::frozen_smoke { struct Event; }
namespace csol::cso_tent { struct Model; struct Sprite; struct Explosion; }
namespace csol::skillfx { struct WorldEffect; }

// Explicitly optional presentation only. Gameplay/state/resource failures must
// never enter this recovery path. One message owner belongs to one map session.
enum class CSOLScenarioVisual : std::uint8_t
{
    BossSkillHint, BossSkillStart, TentacleModel, TentacleDebris, TentacleShake,
    BossImpact, BossBlood, BossBloodScreen, TeddyGround, TeddyAttackModel,
    TeddySparks, TeddyMeteor, TeddyBlackhole, TeddySlide, OberonDebris, HordeTip, Count
};

// Register while preparing the selected scenario, before sending events. The
// engine owns user-message IDs; never retain a guessed ID from the original DLL.
class CCSOLScenarioMessages
{
public:
    bool Register();
    // Human-requested host adaptation: keep gameplay alive after a cosmetic
    // send failure and report the omission once per category, without claiming
    // that the missing packet was sent. Server-thread only, no allocation.
    void WarnVisualFailure(CSOLScenarioVisual visual, const char* detail = nullptr) const;
    bool SendAttackNumber(edict_s* recipient, CSOLDamageNumber message) const;
    bool SendWaveEvent(std::span<const std::uint8_t, 4> payload) const;
    // Original MP11385F80: 27/3, one-based round, total rounds, and a raw
    // float32 game elapsed time. A recipient is used for authoritative replay.
    bool SendRoundClock(int round, int total, float elapsed,
        edict_s* recipient = nullptr) const;
    bool SendClassicLevels(edict_s* recipient, int health, int attack) const;
    bool SendClassicRecoverySound(edict_s* recipient) const;
    bool SendClassicRecovery(edict_s* recipient, bool full) const;
    bool SendWallUpgradeState(bool enabled, int level, edict_s* recipient = nullptr) const;
    bool SendWallUpgrader(int playerIndex) const;
    bool SendWallUpgradeDenied(edict_s* recipient) const;
    // MP11534F20/11535050: caller owns exact valid-client traversal.
    bool SendWallUpgradeIndicator(edict_s* recipient, int entityIndex, bool remove) const;
    bool PlayerClipsReady() const { return m_playerClipMessageId != 0; }
    bool SendPlayerClip(std::span<const std::uint8_t> payload, edict_s* recipient = nullptr) const;
    // Original Boss selection: MPToCL { BYTE27, BYTE7, SHORT id }. There is
    // no trailing string; the caller suppresses the -1 sentinel.
    bool SendBossSkillStart(std::int16_t id) const;
    // ze_counter 114806E0 / 11480640: MSG_ALL MPToCL {65, STRING label, SHORT count}.
    bool SendZeCounter(const char* label, std::int16_t count) const;
    // trigger_nextmap 10828C30 / 10828980: MSG_ALL ZBSVer2 {29, BYTE inside,
    // BYTE participants} and {30, BYTE seconds}.
    bool SendChangeLevelZone(int inside, int participants) const;
    bool SendChangeLevelTimer(int seconds) const;
    // MP 1114C230 / 1114B970: MSG_BROADCAST MPToCL {73, index, short
    // minYaw, maxYaw, minPitch, maxPitch, short 1} and {74, index}.
    bool SendMountWeapon(int index, int minYaw, int maxYaw, int minPitch, int maxPitch) const;
    bool SendDismountWeapon(int index) const;
    // Original Boss retreat (Dione 113BECC6): MSG_ALL MPToCL {27, 26, SHORT
    // type id}; the client removes that Boss health entry.
    bool SendBossRetreat(std::int16_t typeId) const;
    // Original rules354 visual subset: caller resolves one valid recipient
    // and rechecks its map/monster lease between packets.
    bool SendOberonHint(edict_s* recipient, const csol::oberon_hint::Event& event) const;
    // CSO TE147 is engine-private; preserve its frozen-death effect through
    // a dedicated host message, scoped to the original center's PVS.
    bool SendFrozenIce(const csol::frozen_death::IceEvent& event) const;
    bool SendFrozenSmoke(const csol::frozen_smoke::Event& event) const;
    bool SendBossParticipation(edict_s* recipient, int rank, int playerIndex,
        std::int32_t hundreds, int percent) const;
    bool SendBossHealthInit(int appearance, std::int32_t maximum, int entityIndex,
        edict_s* recipient = nullptr) const;
    // CSO PF_WriteFloat_I carries a raw float32 ratio; stock WRITE_COORD
    // would change both its byte length and its precision.
    bool SendBossHealthRatio(int appearance, float health, float maximum, int entityIndex,
        edict_s* recipient = nullptr) const;
    bool SendRoundClearSound() const;
    // Adapt the original final-clear TextMsg to stock CS's single-byte
    // destination format. CSO's extra three bytes require its own decoder.
    bool SendAllRoundsClear(int textMessageId) const;
    // Original Golden TextMsg broadcast: {4,0,7,0} and one fixed key.
    // CSOLSupport owns this extended layout; no player name or reward payload.
    // The lifecycle owner calls this after conversion or for a valid killer.
    bool SendGoldenNotice(bool killed) const;
    bool SendRoundOutcome(bool success) const;
    // Original MPToCL 27/4: byte slot, raw float32 cooldown, signed short count.
    // Call only with the authoritative inventory result; sending is not a debit.
    bool SendConsumableState(edict_s* recipient, unsigned index, float cooldown, int count) const;
    // HudIcon is a shared 16-bit mask. The owner supplies the whole mask.
    bool SendConsumableVisibility(edict_s* recipient, std::uint16_t mask) const;
    bool SendRespawnCountdown(edict_s* recipient, bool automatic, int seconds) const;
    bool SendRespawnUnavailable(edict_s* recipient) const;
    bool SendRevivalHint(edict_s* recipient, bool retry) const;
    bool SendHordeTip(unsigned index) const;
    // Original ZBSVer2 0x1C displays channel 6's "revival not cooled" text.
    bool SendRespawnReloadWait(edict_s* recipient, int seconds) const;
    // Original MPToCL 27/15 and 27/16 are all-client broadcasts.
    bool SendRetryCountdown(int seconds) const;
    bool SendRetryAnnouncement(int playerIndex, int oneBasedRound) const;
    // MP10829020 and the client's case29 reader: two signed LONG values.
    bool SendRetryBudget(int remaining, int initial, edict_s* recipient = nullptr) const;
    bool SendTeamMonsterKills(int team, std::uint16_t count, edict_s* recipient = nullptr) const;
    bool SendRoundRewardState(bool pastRewardRound) const;
    // Original10828CC0: ZBSVer2 { BYTE0x18 (24), STRING, five signed LONGs }.
    // The result owner supplies verified statistics, never guessed defaults.
    // A stock GoldSrc user message allows at most192 payload bytes.
    bool SendFinalResult(edict_s* recipient, std::string_view text,
        std::span<const std::int32_t, 5> values) const;
    // The native CS scoreboard consumes CT/TERRORIST. CSO's C/T labels
    // need client mapping before they can replace these native team names.
    bool SendNativeTeamScore(int messageId, bool ct, std::int16_t score) const;
    // Original death notification: MSG_ONE, byte 200, entity-index short.
    // The death owner enumerates valid client slots, including dead players
    // and both teams, and calls this before beforeDeath/animation. This method
    // sends one packet; it does not replace that owner traversal with MSG_ALL.
    bool SendMonsterDeath(edict_s* recipient, int monsterIndex) const;
    // Original 0x61 attachment removal, broadcast on MPToCL. Model indices
    // and built-in effect IDs use distinct trailing flags (0 and 1).
    bool SendMonsterEffectRemoval(int monsterIndex, int effectId, bool builtIn) const;
    // MP1141D580 / client02811829: original type34 poison attachment.
    // Caller owns local-space rotation, valid-recipient traversal and one
    // shared attachment tag for the whole broadcast operation.
    bool SendBalrog1PoisonAttachment(edict_s* recipient, int monsterIndex,
        const std::array<float,3>& localOffset, float duration, std::uint32_t tag) const;
    bool SendUpgradeTotal(edict_s* recipient, int level, bool increased) const;
    bool SendUpgradeExperience(edict_s* recipient, int percent) const;
    bool SendUpgradeStat(edict_s* recipient, unsigned stat, int level, int cap) const;
    // Original active-ability initialization/activation: 0x24, SHORT subtype,
    // two raw IEEE754 float32 values. Initial second duration is zero.
    bool SendActiveSkillCooldown(edict_s* recipient, int subtype, float cooldown, float duration) const;
    bool SendActiveSkillSnapshot(edict_s* recipient, const csol::abilities::Snapshot&) const;
    // Original head-hit statistic: ZBSVer2 { BYTE 2, LONG signed count }.
    bool SendMonsterHeadHits(edict_s* recipient, std::int32_t count) const;
    // Original kill chain: ZBSVer2 { BYTE 1, LONG signed count }.
    bool SendMonsterKillChain(edict_s* recipient, std::int32_t count) const;
    // MPToCL/199: short entity, byte subtype, two raw IEEE754 float32s.
    // The caller checks OFFSET and its owner before this no-lookup write.
    bool SendMonsterDamageEffect(edict_s* recipient, int monsterIndex,
        int subtype, float height, float magnitude) const;
    // Self recovery: MPToCL/206, style6, flags4, truncated positive delta
    // (which may be zero). The policy resolves the current player index and
    // validates its owner before calling; no entity lookup occurs in a packet.
    bool SendRecoveryNumber(edict_s* recipient, int playerIndex, std::int32_t amount) const;
    // Original ClassMod type2 damage notification: MPToCL { AA, player, D }.
    // D is signed and may be zero/negative; the caller owns float truncation
    // and resolves the recipient/index before opening the packet.
    bool SendClassModMonsterDamage(edict_s* recipient, int playerIndex, std::int32_t amount) const;
    // Original damage-buff hint has one byte only, reliably to the attacker.
    bool SendWeaponDamageBuffHint(edict_s* recipient) const;
    // Original ordinary skill12: 0x51, short10, float1, RGB255. The float is
    // four raw bytes, not GoldSrc's quantized WriteCoord representation.
    bool SendMonsterContactEffect(edict_s* recipient) const;
    // Original ordinary heal skill: MPToCL/4 in the healed entity's PVS,
    // SHORT entity and BYTE effect (13 self, 9 another monster).
    bool SendMonsterHealing(int monsterIndex, const float* origin, bool self) const;
    bool SendMonsterDisarmImpact(const float* origin) const;
    bool SendMonsterHit(const float* origin, bool metal, int amount) const;
    bool SendMonsterStains(edict_s* recipient, std::span<const std::uint8_t> bytes) const;
    bool SendMonsterZombieBomb(const float* origin) const;
    // Original CTentacle effect writers; the owner selects recipients and RNG.
    bool SendBloodScreen(edict_s* recipient) const;
    // MP 114FF3B3..114FF44F: MSG_ONE MPToCL {BYTE 0x4B, 0x52 or 0x57} while
    // the player poison status ticks with the matching +3034..+3036 flag.
    bool SendPoisonScreen(edict_s* recipient, std::uint8_t subtype) const;
    // MP 11493000: MSG_BROADCAST TempEmit attached-emitter block, written in
    // the original field order (string, owner, 6 coords, count, 2 floats,
    // flags|0x800, attachment byte, [group short + byte 1 when flags&0x400],
    // 3 bytes, alpha + RGB bytes, 5 floats, 2 zero floats).
    struct TempEmit
    {
        const char* sprite{};
        int owner{}, attachment{}, count{};
        float interval{}, life{};
        std::int32_t flags{};
        int byte8{}, byte9{}, byte10{};
        float alpha{}, red{}, green{}, blue{};
        std::array<float, 3> offset{}, velocity{};
        float spread{}, size{}, gravity{}, fade{}, growth{};
        int group{};
        // false selects MP 11493570 (entity emitter): flags without |0x800,
        // no attachment byte, and the two trailing floats from tail.
        bool attached{true};
        std::array<float, 2> tail{};
    };
    bool SendTempEmit(const TempEmit& emitter) const;
    // MP 11493730(group, owner): "sprites/dot.spr" stop record for a group.
    bool SendTempEmitStop(int group, int owner) const;
    bool SendTeddyTentacleShake(edict_s* recipient) const;
    bool SendTeddyGiftShake(edict_s* recipient) const;
    bool SendZombieGibs(const Vector& origin, CSOLZombieGibModels models, int count,
        const CSOLMonsterEffectGuard& guard, bool temporaryOnly = false) const;
    bool SendTeddyTentacleDebris(const float* origin, int modelIndex, int count) const;
    // MP10996D40 ground dust differs from the tentacle entity's debris.
    bool SendTeddyGroundDebris(const float* origin, int modelIndex) const;
    // MP10997A90 event1 ->113E7810 and114931C0. These use the same
    // post-damage origin snapshot; smoke is reliable MPToCL/88, not TempEmit.
    bool SendTeddyBlackholeDebris(const float* origin, int modelIndex) const;
    bool SendTeddyBlackholeSmoke(const float* origin) const;
    // CSO private TE133/138 (MSG_PVS at the origin) and TE137 (MSG_BROADCAST),
    // as used by the boomer Free explosion 1155CFC0, carried in CsoMonFX.
    bool SendCsoTent(const csol::cso_tent::Model& tent, const Vector& pvsOrigin,
        const char** failure = nullptr) const;
    bool SendCsoTent(const csol::cso_tent::Sprite& tent) const;
    // MP10996F81 routes by the unrandomized offset, independently of the
    // explosion's visible coordinates. Preserve MSG_PAS, not PVS or MSG_ALL.
    bool SendCsoTent(const csol::cso_tent::Explosion& tent, const Vector& pasOrigin) const;
    // MP109975F0 uses ordinary TE3/sound selector0. Native GoldSrc's default
    // explosion already provides that selector's behavior, without a CSO tail.
    bool SendTeddyMeteorExplosion(const Vector& visualOrigin, const Vector& pasOrigin,
        int modelIndex, std::uint8_t scale) const;
    // MP115303C0 TE145's unreliable all-client delivery. The caller supplies
    // decoded original values, including coordinate/angle quantization.
    bool SendWorldEffect(const csol::skillfx::WorldEffect& effect) const;
    // Original MP114EEAE0: MPToCL54/type0, raw duration, grey RGBA.
    bool SendZombieBombProtection(edict_s* recipient, float duration) const;
    bool SendMonsterSkillShake(edict_t* recipient) const;
    bool SendMonsterTrapDirection(edict_t* recipient, const float* origin) const;
    // One packet per call: false sends the original view kick (3), true
    // sends the original stun sound (15/3). The attack owner checks the
    // recipient's life and session between kick, ScreenShake and sound.
    bool SendOberonImpact(edict_s* recipient, bool stun) const;
    bool SendOberonDebris(const float* origin, const float* size,
        bool landing, int modelIndex) const;
    bool SendOberonExplosion(const float* origin, const float* visualOrigin, int modelIndex) const;
    // Original broadcast 27/2 uses the low 16 bits of the truncated frags.
    bool SendPlayerFrags(int playerIndex, std::int32_t frags) const;
    // Mode15 classification produces at most six candidates per call.
    // NoRibbon affects account submission only, never this client message.
    bool SendAnnounceRibbons(edict_s* recipient, std::span<const std::uint8_t> ids) const;
    // MPToCL2/0x40 uses globally allocated IDs in each player's label list.
    // A duration is a raw IEEE754 float, including the permanent sentinel.
    bool SendStatusLabel(edict_s* recipient, std::int32_t label, bool style,
        std::int32_t type, float remaining) const;
    bool RemoveStatusLabel(edict_s* recipient, std::int32_t label) const;
    bool ClearStatusLabels(edict_s* recipient) const;
    int MessageId() const { return m_messageId; }
private:
    friend class CCSOLScenarioDeathNotice;
    friend bool CSOL_SendMonsterDeathNotice(const CCSOLScenarioMessages&,
        const CSOLMonsterEffectGuard&, csol::scenario::ConfigError&);
    // The traversal resolves OFFSET and checks its session immediately after
    // that engine callback. This private entry performs no second lookup.
    bool WriteMonsterDeath(edict_s* recipient, int monsterIndex) const;
    bool WriteMonsterExplosion(const float* origin, int effect, float zOffset) const;
    bool SendRespawnText(edict_s* recipient, const char* token, const char* argument) const;
    int m_messageId{};
    int m_upgradeMessageId{};
    int m_statusMessageId{};
    int m_skillSnapshotId{};
    int m_monsterEffectId{};
    int m_playerClipMessageId{};
    int m_frozenIceMessageId{};
    int m_frozenSmokeMessageId{};
    int m_consumableIconMessageId{};
    int m_respawnTextMessageId{};
    int m_respawnHintMessageId{};
    int m_valueSyncMessageId{};
    int m_tempEmitMessageId{};
    int m_worldEffectMessageId{};
    mutable std::uint32_t m_visualWarnings{};
};
