// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Pure, engine-free stages of the CSOL TeddyBear Boss (ZT 32100, skill 1003).
// Evidence: MP SHA256 39f962f34816411e615f01e5279d914204f7fd07c5a5112b0b303acafe0308b2,
// docs/2026-11-05_实现-泰迪熊BOSS-report.md. The live owner keeps engine/lease
// checks and calls these in the original order; nothing here sends messages.

#include "boss_skills.hpp"

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace csol::scenario::teddy
{
inline constexpr std::int32_t TypeId = 32100;
inline constexpr std::int16_t SkillKey = 1003;

// TeddyBear +1C4 = 10997260 maps SK row types to TeddyBearState classes.
enum class Skill : std::int16_t
{
    SpawnEvent = 170, Attack1 = 171, Attack2 = 172, Sliding = 173, CandyTentacle = 174,
    Blackhole = 175, Blackhole2 = 176, Meteor = 177, Change = 178,
};
// Any other row type receives FSMBasedImprov's NullSkill (117FE878).
bool KnownSkill(std::int16_t type);

// Timeline event IDs used by FSMBasedImprov/TeddyBear handlers.
inline constexpr int EventSectorDamage = 1000; // 1093CF40 -> 113E6670
inline constexpr int EventRoundDamage = 1001;  // 1093CF40 -> 1093A4A0
inline constexpr int EventEnd = 1003;          // 1093CF40 -> top.SetState(0)

// FSM TimerState+0C. Events keep insertion order; 10939FF0 fires every unfired
// event with now >= float(start + time), then erases fired entries. Reset
// (109367E0) stops the clock and marks every event fired, which is equivalent
// to dropping them because a fired event is never delivered again.
class Timeline
{
public:
    void Reset() { m_start = -1.0f; m_events.clear(); }
    void Add(float time, int id) { m_events.push_back({time, id}); }
    void Start(float now) { m_start = now; }
    bool Running() const { return !(0.0f > m_start); }
    // Returns due IDs in order and removes them. Not running: nothing.
    std::vector<int> Due(float now);
    std::size_t Pending() const { return m_events.size(); }

private:
    struct Event { float time; int id; };
    float m_start{-1.0f};
    std::vector<Event> m_events;
};

// Enter schedules. Each returns the events added after the state's own
// Reset/Start, matching the original Enter function (address in .cpp).
// Common skill Enter 1093B200: (cos==-1 ? 1001 : 1000) at damageDelay, 1003 at aniTime.
void ScheduleSkill(Skill skill, const BossSkillRow& row, Timeline& timeline, float now);
// NullSkill Enter 10936BB0: event0 at 2.0.
void ScheduleNullSkill(Timeline& timeline, float now);
// StateChaseTarget Enter 10936C00: event0 at forceAttackTime.
void ScheduleChase(const BossSkillRow& row, Timeline& timeline, float now);
// Common skill Enter sets the row sequence; Change (10995C80) also does.
bool SetsRowSequence(Skill skill);

struct PlayerCandidate
{
    int slot{}, team{};
    std::uint32_t flags{};
    bool exists{}, alive{};
    std::array<float, 3> origin{};
};
struct Subject
{
    int team{};
    float health{}, maxHealth{};
    std::array<float, 3> origin{};
};

// FSMBasedImprov +1D0 = 10937FD0 without the forced-type path (+1E9C is
// never set for TeddyBear). Differs from Oberon 113E9180 by rejecting rows
// whose signed ratio <= 0 and by the class filter +1CC (TeddyBear: always
// true). Rows are scanned in SK order; players in ascending client slot.
bool Candidates(const BossSkills& skills, std::int16_t key, const Subject& subject,
    std::span<const PlayerCandidate> players, float now,
    BossSkillCandidates& output, ConfigError& error,
    bool (*allowed)(const void*, const BossSkillRow&) = nullptr, const void* owner = nullptr);

// FSM +18C = 10939DA0 locomotion animation. dx/dy are the D0 0.1-second
// origin deltas (+2B4/+2B8). framerate is set only for walk/run.
enum class Locomotion { Idle, Walk, Run };
struct LocomotionSequence
{
    Locomotion kind{Locomotion::Idle};
    std::optional<float> framerate;
};
LocomotionSequence SelectLocomotion(float dx, float dy);

// StateChaseTarget::Update 10939870 start condition. distance is the 3D
// float(sqrt(double)) host-to-target origin distance (10938800); the facing
// direction is the normalized XY target delta (109386E0: zero length ->
// (0,0,1); no live target -> (1,0,0), handled by the owner).
std::array<float, 3> ChaseDirection(const std::array<float, 3>& host, const std::array<float, 3>& target);
float ChaseDistance(const std::array<float, 3>& host, const std::array<float, 3>& target);
bool ChaseReady(const BossSkillRow& row, float distance, float yaw,
    const std::array<float, 3>& direction);

// StatePush (10937150 configure, 10939C10 update). Direction normalized in
// 3D, zero -> (0,0,1). Speed decays by speed/duration*(1/30) each update.
struct Push
{
    std::array<float, 3> direction{0, 0, 1};
    float speed{}, duration{};
    bool effect{}, lift{};
};
Push ConfigurePush(const std::array<float, 3>& direction, float speed, float duration,
    bool effect, bool lift);
// Returns the velocity written to pev for this update.
std::array<float, 3> StepPush(Push& push);

// Sliding Enter 10995F10 direction: (target-host).xy, z=0, normalized;
// zero length stores (0,0,1).
std::array<float, 3> SlidingDirection(const std::array<float, 3>& host, const std::array<float, 3>& target);

// 1093A1A0 via 1093A4A0(0): event 1001 round attack. hostFeetZ is
// host.mins.z+origin.z; targetFeetZ likewise. Knockback uses the
// unnormalized origin XY delta (113E77C0 scale 1).
struct RoundHit
{
    float damage{};
    std::array<float, 3> impulse{};
};
std::optional<RoundHit> RoundAttack(const BossSkillRow& row, const std::array<float, 3>& host,
    float hostFeetZ, const std::array<float, 3>& target, float targetFeetZ);

// TeddyBear +E0 = 109982D0 knockback: 113E77C0 with the never-written
// CZombiImprov +1E28/+1E2C (constructor 113EB5F2/113EB5FC zero), scale 1.
std::array<float, 3> SlidingContactImpulse(const BossSkillRow& row);

// FSM 109361F0 velocity tail: no friction (factor -0.0), normalize
// (zero -> (1,0)), then clamp the length to maxspeed.
std::array<float, 2> ChaseVelocity(std::array<float, 2> planar, float maxSpeed);

// SK174 calculation stages only. The engine integration remains Unsupported
// until its entity, original messages and resource consumers are restored.
// Evidence: docs/2026-11-05_审计-泰迪熊糖果触手-report.md.
enum class CandyPattern { Ray, Spiral, Players };
struct CandyEvent
{
    CandyPattern pattern{};
    float side{}, groundDistance{};
};
std::optional<CandyEvent> SelectCandyEvent(int id); // 10997D20

struct CandyRay
{
    float distance{}, side{}, delay{};
};
// 109388C0: 8 rays, or 6 groups of 8 spiral points. orientationState is the
// original +1E38 value, whose Teddy producer is still pending investigation.
std::optional<CandyRay> SelectCandyRay(const CandyEvent&, unsigned index, int orientationState);
// Forward comes from 11530060 (yaw only); engine/target access stays external.
std::array<float, 3> CandyRayPosition(const std::array<float, 3>& origin,
    const std::array<float, 2>& forward, const CandyRay&);
std::array<float, 3> CandyPrediction(const std::array<float, 3>& boss,
    const std::array<float, 3>& player, const std::array<float, 3>& velocity);

struct CandyConfiguration
{
    std::array<float, 3> origin{};
    float damage{}, side{}, up{}, radius{126.0f};
};
// 113E7630 adds 2 to the planned Z after the caller already subtracted 4.
CandyConfiguration ConfigureCandy(const BossSkillRow&, const std::array<float, 3>& planned);

struct CandyTick { bool activate{}, retire{}; float nextThink{}; };
class CandyClock
{
public:
    // 113E96F0: expiry is (1.5 + now) + delay, with that float ordering.
    void Arm(float now, float delay);
    CandyTick Tick(float now); // 113E9760: activate before checking expiry
    float ActivateAt() const { return m_activate; }
    float ExpireAt() const { return m_expire; }
private:
    float m_activate{}, m_expire{};
    bool m_pending{}, m_retired{true};
};

// Type3's first blast does not filter teams. The engine caller separately
// rejects null/dead players and flags exactly equal to 0x80000000.
// XY radius is strict, Z endpoints inclusive. Falloff divides by radius².
std::optional<RoundHit> CandyBlast(const CandyConfiguration&, const std::array<float, 3>& target);
float CandyTouchDamage(const CandyConfiguration&); // float(double(damage)*0.3)
// Touch calls damage first, then applies this only for original Classify=17.
std::array<float, 3> CandyTouchVelocity(const CandyConfiguration&,
    const std::array<float, 3>& target, const std::array<float, 3>& velocity);
float ClampCandyVertical(const CandyConfiguration&, float velocity);
}
