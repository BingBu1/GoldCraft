// SPDX-License-Identifier: GPL-3.0-or-later
#include "teddy_bear.hpp"
#include "oberon_combat.hpp"

#include <bit>
#include <cmath>

#pragma clang fp contract(off)

namespace csol::scenario::teddy
{
namespace
{
using Vec3 = std::array<float, 3>;
float Sqrt(float square) { return static_cast<float>(std::sqrt(static_cast<double>(square))); }
bool Finite(const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
std::int32_t AddWeight(std::int32_t sum, std::int16_t ratio)
{ return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(sum) + std::bit_cast<std::uint32_t>(std::int32_t{ratio})); }
}

bool KnownSkill(std::int16_t type) { return type >= 170 && type <= 178; }

std::vector<int> Timeline::Due(float now)
{
    std::vector<int> due;
    if (!Running()) return due;
    // 10939FF0: fire in list order, then erase the fired nodes.
    std::erase_if(m_events, [&](const Event& event)
    {
        const float at = event.time + m_start;
        if (!(now >= at)) return false;
        due.push_back(event.id);
        return true;
    });
    return due;
}

void ScheduleSkill(Skill skill, const BossSkillRow& row, Timeline& timeline, float now)
{
    const auto common = [&]
    {
        // 1093B200: event id by damageDegree cosine (exactly -1 -> 1001).
        timeline.Reset();
        timeline.Add(row.damageDelay, row.damageCosine == -1.0f ? EventRoundDamage : EventSectorDamage);
        timeline.Add(row.animationTime, EventEnd);
        timeline.Start(now);
    };
    switch (skill)
    {
    case Skill::SpawnEvent: // 109960B0
        timeline.Reset();
        timeline.Add(8.0f, 0);
        timeline.Add(row.animationTime, EventEnd);
        timeline.Start(now);
        return;
    case Skill::Attack1: // 109959F0 (+ face target; owner's job)
        common();
        return;
    case Skill::Attack2: // 10995A60
        common();
        timeline.Add(0.7f, 0);
        return;
    case Skill::Sliding: // 10995F10
        common();
        timeline.Add(1.0f, 0);
        return;
    case Skill::CandyTentacle: // 10995C00
        common();
        timeline.Add(1.5f, 0); timeline.Add(3.5f, 1); timeline.Add(5.5f, 2);
        timeline.Add(6.5f, 3); timeline.Add(7.0f, 4); timeline.Add(7.5f, 5);
        return;
    case Skill::Blackhole: // 10995B50: common, then Reset and replace.
        common();
        timeline.Reset();
        timeline.Add(0.5f, 0); timeline.Add(5.0f, 1); timeline.Add(row.animationTime, EventEnd);
        timeline.Start(now);
        return;
    case Skill::Blackhole2: // 10995A80
        common();
        timeline.Reset();
        timeline.Add(1.0f, 0); timeline.Add(4.5f, EventRoundDamage); timeline.Add(4.9f, 1);
        timeline.Add(row.animationTime, EventEnd);
        timeline.Start(now);
        return;
    case Skill::Meteor: // 10995D20
        common();
        timeline.Add(4.1f, 2);
        return;
    case Skill::Change: // 10995C80 (no common Enter)
        timeline.Reset();
        timeline.Add(row.animationTime, EventEnd);
        timeline.Add(4.5f, 0);
        timeline.Start(now);
        return;
    }
}

void ScheduleNullSkill(Timeline& timeline, float now)
{
    timeline.Reset();
    timeline.Add(2.0f, 0);
    timeline.Start(now);
}

void ScheduleChase(const BossSkillRow& row, Timeline& timeline, float now)
{
    timeline.Reset();
    timeline.Add(row.forceAttackTime, 0);
    timeline.Start(now);
}

bool SetsRowSequence(Skill) { return true; }

bool Candidates(const BossSkills& skills, std::int16_t key, const Subject& subject,
    std::span<const PlayerCandidate> players, float now,
    BossSkillCandidates& output, ConfigError& error,
    bool (*allowed)(const void*, const BossSkillRow&), const void* owner)
{
    error = {};
    int previous{};
    for (const auto& player : players)
    {
        if (player.slot <= previous || player.slot > 32)
        { error.message = "TeddyBear skill targets must be unique ascending client slots 1..32"; return false; }
        previous = player.slot;
    }
    BossSkillCandidates result;
    const auto& table = skills.Table();
    const auto group = table.groups.find(key);
    if (group != table.groups.end())
    {
        const float health = (subject.health / subject.maxHealth) * 100.0f;
        for (const auto index : group->second)
        {
            const auto& row = table.rows[index];
            if (allowed && !allowed(owner, row)) continue;
            const auto* state = skills.State(index);
            if (!state) { error.message = "TeddyBear SK row state is missing"; return false; }
            // +1CC TeddyBear = 10611E60 (always true).
            if (!(now > state->cooldownDeadline) || !(health >= row.startHealthMin) ||
                !(row.startHealthMax >= health) || !(row.ratio > 0)) continue;
            for (const auto& player : players)
            {
                if (!player.exists || player.team == subject.team ||
                    player.flags == 0x80000000u || !player.alive) continue;
                const float x = player.origin[0] - subject.origin[0];
                const float y = player.origin[1] - subject.origin[1];
                const float z = player.origin[2] - subject.origin[2];
                const float distance = (y * y + x * x) + z * z;
                if (!(distance >= row.startDistanceMinSquared) || !(row.startDistanceMaxSquared >= distance))
                    continue;
                result.entries.push_back({index, player.slot});
            }
        }
    }
    for (std::size_t i = 0; i < result.entries.size(); ++i)
    {
        const auto ratio = table.rows[result.entries[i].row].ratio;
        result.total = AddWeight(result.total, ratio);
        if (static_cast<std::uint16_t>(ratio) == 0xFF) { result.priority = i; break; }
    }
    output = std::move(result);
    return true;
}

LocomotionSequence SelectLocomotion(float dx, float dy)
{
    const float square = dx * dx + dy * dy;
    if (square > 400.0f)
    {
        const float rate = Sqrt(square) * 0.03f + 0.4f;
        return {Locomotion::Run, 1.0f < rate ? 1.0f : rate};
    }
    if (square > 0.0f)
        return {Locomotion::Walk, Sqrt(square) * std::bit_cast<float>(std::uint32_t{0x3dcbfb16}) + 0.4f};
    return {};
}

std::array<float, 3> ChaseDirection(const Vec3& host, const Vec3& target)
{
    const float dy = target[1] - host[1], dx = target[0] - host[0];
    const float length = Sqrt((dy * dy + dx * dx) + 0.0f);
    if (length == 0.0f) return {0.0f, 0.0f, 1.0f};
    const float inverse = 1.0f / length;
    return {inverse * dx, inverse * dy, inverse * 0.0f};
}

float ChaseDistance(const Vec3& host, const Vec3& target)
{
    const float x = target[0] - host[0], y = target[1] - host[1], z = target[2] - host[2];
    return Sqrt((y * y + x * x) + z * z);
}

bool ChaseReady(const BossSkillRow& row, float distance, float yaw, const Vec3& direction)
{
    if (!(row.damageDistance >= distance)) return false;
    const auto forward = oberon::Forward(yaw); // 11530060: (cos, sin, 0)
    const float dot = (forward[1] * direction[1] + forward[0] * direction[0]) + 0.0f * direction[2];
    return dot > row.damageCosine;
}

Push ConfigurePush(const Vec3& direction, float speed, float duration, bool effect, bool lift)
{
    Push push;
    const float length = Sqrt((direction[0] * direction[0] + direction[1] * direction[1]) +
        direction[2] * direction[2]);
    if (length == 0.0f) push.direction = {0.0f, 0.0f, 1.0f};
    else
    {
        const float inverse = 1.0f / length;
        push.direction = {direction[0] * inverse, direction[1] * inverse, direction[2] * inverse};
    }
    push.speed = speed;
    push.effect = effect;
    push.duration = duration;
    push.lift = lift;
    return push;
}

std::array<float, 3> StepPush(Push& push)
{
    const float decay = (push.speed / push.duration) * std::bit_cast<float>(std::uint32_t{0x3d088889});
    const float next = push.speed - decay;
    push.speed = 0.0f > next ? 0.0f : next;
    Vec3 velocity{push.speed * push.direction[0], push.speed * push.direction[1], push.speed * push.direction[2]};
    if (velocity[2] == 0.0f && push.lift) velocity[2] = 10.0f;
    return velocity;
}

std::array<float, 3> SlidingDirection(const Vec3& host, const Vec3& target)
{
    const float x = target[0] - host[0], y = target[1] - host[1], z = 0.0f;
    const float length = Sqrt((x * x + y * y) + z * z);
    if (!(length > 0.0f)) return {0.0f, 0.0f, 1.0f};
    return {x / length, y / length, z / length};
}

std::optional<RoundHit> RoundAttack(const BossSkillRow& row, const Vec3& host, float hostFeetZ,
    const Vec3& target, float targetFeetZ)
{
    if (!Finite(host) || !Finite(target) || !std::isfinite(hostFeetZ) || !std::isfinite(targetFeetZ)) return {};
    const float center = hostFeetZ + row.damageHeight;
    const float band = std::bit_cast<float>(std::uint32_t{0x426c3852}); // 59.055
    const float minimum = center - band, maximum = center + band;
    const float dx = target[0] - host[0], dy = target[1] - host[1], dz = target[2] - host[2];
    const float distance = Sqrt((dy * dy + dx * dx) + dz * dz);
    if (!(row.damageDistance > distance) || !(targetFeetZ > minimum) || !(maximum > targetFeetZ)) return {};
    const float side = 1.0f * row.kickSide;
    return RoundHit{row.damage, {side * dx, side * dy, 1.0f * row.kickUp}};
}

std::array<float, 3> SlidingContactImpulse(const BossSkillRow& row)
{
    const float side = 1.0f * row.kickSide;
    return {side * 0.0f, side * 0.0f, 1.0f * row.kickUp};
}

std::array<float, 2> ChaseVelocity(std::array<float, 2> planar, float maxSpeed)
{
    const float length = Sqrt(planar[0] * planar[0] + planar[1] * planar[1]);
    std::array<float, 2> direction{1.0f, 0.0f};
    if (length > 0.0f) direction = {planar[0] / length, planar[1] / length};
    const float speed = maxSpeed < length ? maxSpeed : length;
    return {direction[0] * speed, direction[1] * speed};
}

std::optional<CandyEvent> SelectCandyEvent(int id)
{
    // MP10997D20, including its two jump tables. Event1000 is ignored.
    switch (id)
    {
    case 0: return CandyEvent{CandyPattern::Ray, -5.0f, 150.0f};
    case 1: return CandyEvent{CandyPattern::Ray, 40.0f, 150.0f};
    case 2: return CandyEvent{CandyPattern::Ray, -50.0f, 150.0f};
    case 3: case 4: return CandyEvent{CandyPattern::Spiral, -15.0f, 180.0f};
    case 5: return CandyEvent{CandyPattern::Players, -15.0f, 180.0f};
    default: return {};
    }
}

std::optional<CandyRay> SelectCandyRay(const CandyEvent& event, unsigned index, int orientationState)
{
    unsigned radial{};
    float side{}, delay{};
    if (event.pattern == CandyPattern::Ray)
    {
        if (index >= 8) return {};
        radial = index;
        side = event.side;
        delay = (index & 1u) ? 0.6f : 0.8f;
    }
    else if (event.pattern == CandyPattern::Spiral)
    {
        if (index >= 48) return {};
        const unsigned group = index / 8;
        radial = index % 8;
        const int angle = static_cast<int>(group * 4) +
            (orientationState <= 1 ? -static_cast<int>(radial) : static_cast<int>(radial));
        side = static_cast<float>((angle + 2) * 15);
        delay = ((group & 1u) == (radial & 1u)) ? 0.6f : 0.8f;
    }
    else return {};
    const float distance = static_cast<float>(6 + radial * 4) *
        std::bit_cast<float>(std::uint32_t{0x421d7ae1});
    return CandyRay{distance, side, static_cast<float>(radial) * 0.3f + delay};
}

std::array<float, 3> CandyRayPosition(const Vec3& origin,
    const std::array<float, 2>& forward, const CandyRay& ray)
{
    return {(ray.distance * forward[0] + origin[0]) + 0.0f,
        (ray.distance * forward[1] + origin[1]) + 0.0f,
        (ray.distance * 0.0f + origin[2]) - 4.0f};
}

std::array<float, 3> CandyPrediction(const Vec3& boss, const Vec3& player, const Vec3& velocity)
{
    // 1093908F: no player Z or vertical velocity in this branch.
    return {velocity[0] * 1.25f + player[0], velocity[1] * 1.25f + player[1], boss[2] - 4.0f};
}

CandyConfiguration ConfigureCandy(const BossSkillRow& row, const Vec3& planned)
{
    return {{planned[0] + 0.0f, planned[1] + 0.0f, planned[2] + 2.0f},
        row.damage, row.kickSide, row.kickUp * 3.0f, 126.0f};
}

void CandyClock::Arm(float now, float delay)
{
    m_expire = (1.5f + now) + delay;
    m_activate = delay + now;
    m_pending = true;
    m_retired = false;
}

CandyTick CandyClock::Tick(float now)
{
    if (m_retired) return {};
    const bool activate = now > m_activate && m_pending;
    if (activate) m_pending = false;
    const bool retire = now > m_expire;
    if (retire) m_retired = true;
    return {activate, retire, now + 0.1f};
}

std::optional<RoundHit> CandyBlast(const CandyConfiguration& candy, const Vec3& target)
{
    if (!Finite(candy.origin) || !Finite(target) || !std::isfinite(candy.radius) ||
        !(candy.radius > 0) || !std::isfinite(candy.damage) ||
        !std::isfinite(candy.side) || !std::isfinite(candy.up)) return {};
    const float x = target[0] - candy.origin[0], y = target[1] - candy.origin[1];
    const float square = y * y + x * x;
    const float radiusSquare = candy.radius * candy.radius;
    if (!(radiusSquare > square) || target[2] > candy.origin[2] + 20.0f ||
        target[2] < candy.origin[2] - 10.0f) return {};
    const float distance = Sqrt(square);
    // 113E9D11 deliberately divides by the earlier radius² temporary.
    const float scale = 1.0f - distance / radiusSquare;
    const float side = scale * candy.side;
    // Host safety: preserve damage/up at the undefined coincident direction;
    // never propagate the original (1/0)*0 NaNs into player movement.
    const float inverse = distance > 0.0f ? 1.0f / distance : 0.0f;
    return RoundHit{scale * candy.damage,
        {(inverse * x) * side, (inverse * y) * side, scale * candy.up}};
}

float CandyTouchDamage(const CandyConfiguration& candy)
{
    return static_cast<float>(static_cast<double>(candy.damage) * 0.3);
}

std::array<float, 3> CandyTouchVelocity(const CandyConfiguration& candy,
    const Vec3& target, const Vec3& velocity)
{
    const float x = target[0] - candy.origin[0], y = target[1] - candy.origin[1];
    const float inverse = oberon::InverseLength(x * x + y * y);
    return {((x * inverse) * candy.side) * 0.5f + velocity[0],
        ((y * inverse) * candy.side) * 0.5f + velocity[1],
        ClampCandyVertical(candy, velocity[2] + candy.up)};
}

float ClampCandyVertical(const CandyConfiguration& candy, float velocity)
{
    const float maximum = candy.up * 1.5f;
    return velocity > maximum ? maximum : velocity;
}
}
