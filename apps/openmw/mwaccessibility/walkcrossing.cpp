#include "walkcrossing.hpp"

#include "hazard.hpp"
#include "spokenformat.hpp"
#include "walkdive.hpp"
#include "walkjourney.hpp"

#include <array>
#include <chrono>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

#include <components/debug/debuglog.hpp>
#include <components/detournavigator/navigatorutils.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadscpt.hpp>
#include <components/esm3/loadskil.hpp>
#include <components/l10n/manager.hpp>
#include <components/misc/constants.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/mechanicsmanager.hpp"
#include "../mwbase/world.hpp"
#include "../mwmechanics/activespells.hpp"
#include "../mwmechanics/actorutil.hpp"
#include "../mwmechanics/npcstats.hpp"
#include "../mwmechanics/pathfinding.hpp"
#include "../mwphysics/constants.hpp"
#include "../mwphysics/raycasting.hpp"
#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/esmstore.hpp"
#include "../mwworld/worldmodel.hpp"

namespace MWAccessibility
{
    std::optional<float> waterLevelAt(const MWWorld::Ptr& player, const osg::Vec3f& p)
    {
        // Water surface height at a world point. Interiors use the player's
        // current cell (a route on the loaded mesh won't leave it); exteriors
        // resolve the cell the point falls in, since a long route crosses
        // several cells with different water levels (the sea vs an inland pool).
        // nullopt when that cell has no water at all.
        const auto* playerCell = player.getCell()->getCell();
        if (!playerCell->isExterior())
        {
            if (!playerCell->hasWater())
                return std::nullopt;
            return player.getCell()->getWaterLevel();
        }
        const auto worldspace = playerCell->getWorldSpace();
        const ESM::ExteriorCellLocation loc = ESM::positionToExteriorCellLocation(p.x(), p.y(), worldspace);
        try
        {
            const MWWorld::CellStore& store
                = MWBase::Environment::get().getWorldModel()->getExterior(loc, /*forceLoad=*/false);
            if (!store.getCell()->hasWater())
                return std::nullopt;
            return store.getWaterLevel();
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    WalkSurface walkSurface(MWBase::World& world, const MWWorld::Ptr& player, float depthMargin)
    {
        const auto half = world.getHalfExtents(player);
        const float swimDepth = 2 * world.getHalfExtents(player, true).z()
            * world.getStore().get<ESM::GameSetting>().find("fSwimHeightScale")->mValue.getFloat();
        return { *world.getRayCasting(), half, [player, swimDepth, depthMargin](const osg::Vec3f& p) {
                    const auto water = waterLevelAt(player, p);
                    return water && p.z() + swimDepth < *water + depthMargin;
                } };
    }

    // Predict the fall damage \p player would take from a fall of \p fallHeight
    // units, mirroring the engine's getFallDamage (mwmechanics/character.cpp):
    // acrobatics and any active Jump effect reduce the effective height, then
    // the GMST curve converts it to HP. Kept in lock-step with the engine so the
    // fall-arrest danger test reflects the damage the player would ACTUALLY take
    // -- a strong character survives a fall a weak one wouldn't, and we respect
    // that instead of arresting on a fixed distance. Returns 0 below the
    // damage-onset distance.
    float predictFallDamage(const MWWorld::Ptr& player, float fallHeight)
    {
        const MWWorld::Store<ESM::GameSetting>& store
            = MWBase::Environment::get().getWorld()->getStore().get<ESM::GameSetting>();
        const float fallDistanceMin = store.find("fFallDamageDistanceMin")->mValue.getFloat();
        if (fallHeight < fallDistanceMin)
            return 0.0f;

        const float acrobaticsSkill = player.getClass().getSkill(player, ESM::Skill::Acrobatics);
        const float jumpSpellBonus = player.getClass()
                                         .getCreatureStats(player)
                                         .getMagicEffects()
                                         .getOrDefault(ESM::MagicEffect::Jump)
                                         .getMagnitude();
        const float fallAcroBase = store.find("fFallAcroBase")->mValue.getFloat();
        const float fallAcroMult = store.find("fFallAcroMult")->mValue.getFloat();
        const float fallDistanceBase = store.find("fFallDistanceBase")->mValue.getFloat();
        const float fallDistanceMult = store.find("fFallDistanceMult")->mValue.getFloat();

        float x = fallHeight - fallDistanceMin;
        x -= (1.5f * acrobaticsSkill) + jumpSpellBonus;
        x = std::max(0.0f, x);

        const float a = fallAcroBase + fallAcroMult * (100.0f - acrobaticsSkill);
        x = fallDistanceBase + fallDistanceMult * x;
        x *= a;
        return x;
    }

    void WalkHazardBounds::include(osg::BoundingBox bounds, const osg::Vec3f& half)
    {
        if (!bounds.valid())
        {
            mIncomplete = true;
            return;
        }

        // Include all nine rays, even at a rotating corner. Extend the
        // box down for a ray starting above the feet and up for a ray
        // ending below them. Leave a margin for collision tolerances.
        constexpr float margin = 2.f;
        const float reach = std::hypot(half.x(), half.y()) + margin;
        bounds._min -= osg::Vec3f(reach, reach, Constants::sStepSizeUp + margin);
        bounds._max += osg::Vec3f(reach, reach, MWPhysics::sStepSizeDown + margin);
        mAreas.push_back(bounds);
    }

    bool WalkHazardBounds::mayTouch(const osg::Vec3f& point) const
    {
        return mIncomplete
            || std::any_of(mAreas.begin(), mAreas.end(), [&](const auto& area) { return area.contains(point); });
    }

    namespace
    {
        // Only the synchronous proposal uses this snapshot. Never infer
        // the size of a floor or trap from its origin or visual model.
        WalkHazardBounds hazardBounds(const MWBase::World& world, const WalkSurface& surface)
        {
            const auto& cells = world.getActiveCells();
            const auto& scripts = world.getStore().get<ESM::Script>();
            WalkHazardBounds result;
            result.mIncomplete = cells.empty();
            std::unordered_map<ESM::RefId, bool> seen;
            for (const auto* cell : cells)
            {
                const bool scanned = cell->forEachConst([&](const MWWorld::ConstPtr& object) {
                    const auto id = object.getClass().getScript(object);
                    if (id.empty())
                        return true;
                    auto [it, inserted] = seen.try_emplace(id);
                    if (inserted)
                    {
                        const auto* record = scripts.search(id);
                        it->second = record && parseHazardScript(record->mScriptText).isHazard();
                    }
                    // Tiles can share a script but have different bounds.
                    if (it->second)
                        result.include(surface.mPhysics.getBoundingBox(object), surface.mHalf);
                    return !result.mIncomplete;
                });
                if (!scanned)
                {
                    result.mIncomplete = true;
                    break;
                }
            }
            return result;
        }

        // Use the surface actually struck under the actor. A nearby lava
        // origin can be hundreds of units away or underneath a safe bridge.
        HazardObject terrainAt(const WalkSurface& surface, const osg::Vec3f& p, ESM::RefNum* ref = nullptr)
        {
            // Some animated floor traps are doors. Their collision class
            // does not change what their standing/contact script does.
            constexpr int mask
                = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
            const auto floor = surface.mPhysics.castRay(
                p + osg::Vec3f(0, 0, Constants::sStepSizeUp), p - osg::Vec3f(0, 0, MWPhysics::sStepSizeDown), mask);
            if (!floor.mHit || floor.mHitObject.isEmpty())
                return {};
            const auto& object = floor.mHitObject;
            const auto& cls = object.getClass();
            const auto id = cls.getScript(object);
            if (id.empty())
                return {};
            const auto* record = MWBase::Environment::get().getESMStore()->get<ESM::Script>().search(id);
            if (!record)
                return {};
            const auto effect = parseHazardScript(record->mScriptText);
            if (!effect.isHazard())
                return {};
            if (ref)
                *ref = object.getCellRef().getRefNum();
            return { hazardDisplayName(
                         cls.getName(object), object.getCellRef().getRefId().toString(), cls.getModel(object).value()),
                floor.mHitPos, effect.mDamagePerSecond, effect.mContact };
        }

        // A rotating box can touch an object with a corner while its centre
        // is on ordinary ground. Include the corner's full swept radius.
        // Query the actual supporting surfaces to keep a bridge over a
        // damage field distinct from contact with that field.
        template <class Reject>
        bool checkFootprint(const WalkSurface& surface, const osg::Vec3f& p, const Reject& reject)
        {
            const float x = surface.mHalf.x();
            const float y = surface.mHalf.y();
            const float r = std::hypot(x, y);
            for (const auto& offset :
                { osg::Vec3f(), osg::Vec3f(x, y, 0), osg::Vec3f(x, -y, 0), osg::Vec3f(-x, y, 0), osg::Vec3f(-x, -y, 0),
                    osg::Vec3f(r, 0, 0), osg::Vec3f(-r, 0, 0), osg::Vec3f(0, r, 0), osg::Vec3f(0, -r, 0) })
            {
                ESM::RefNum ref;
                const auto hazard = terrainAt(surface, p + offset, &ref);
                if (hazard.mContact != HazardContact::None && reject(hazard, ref))
                    return true;
            }
            return false;
        }

        bool onHazard(const WalkSurface& surface, const osg::Vec3f& p)
        {
            return checkFootprint(surface, p, [](const auto&, const auto&) { return true; });
        }
    }

    std::optional<WalkContact> hazardAhead(const WalkSurface& surface, const osg::Vec3f& start,
        const osg::Vec3f& direction, float distance, const WalkReach& contact)
    {
        if (distance <= 0.f)
            return {};
        // Follow the floor under the next few steps. A ray from high
        // above can hit a different level. Never extend beyond the turn.
        const int steps = std::clamp(static_cast<int>(std::ceil(distance / 12.f)), 1, 16);
        auto floor = start;
        for (int i = 1; i <= steps; ++i)
        {
            const auto point = start + direction * (distance * i / steps);
            WalkSurface::StepFailure failure;
            const auto next = surface.step(floor, point, false, &failure);
            if (!next)
            {
                if (failure == WalkSurface::StepFailure::Water)
                    return WalkContact{ point, true };
                break;
            }
            floor = *next;
            if (contact ? contact(floor) : onHazard(surface, floor))
                return WalkContact{ floor, false };
        }
        return {};
    }

    static TerrainRoute terrainFrom(const MWWorld::Ptr& player, const WalkSurface& surface, const osg::Vec3f& start,
        const std::deque<osg::Vec3f>& path, CrossingPlan& plan, bool tryDetour)
    {
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        auto safe = surface;
        safe.mDeepWater = [&](const osg::Vec3f& p) { return surface.mDeepWater(p) || onHazard(surface, p); };

        // Leave extra room when turning around a field. A waypoint has
        // a tolerance, and a moving character rounds the corner slightly.
        auto around = surface;
        around.mHalf += osg::Vec3f(10.f, 10.f, 0.f);
        auto detourGround = surface;
        detourGround.mDeepWater = [&](const osg::Vec3f& p) { return safe.mDeepWater(p) || onHazard(around, p); };

        // Find the first continuous field and a safe place to stop just
        // beyond it. Use the same bounded dry detour as ordinary recovery.
        auto from = start;
        float clear = 0.f;
        float damage = 0.f;
        for (auto it = path.begin(); it != path.end(); ++it)
        {
            const auto delta = *it - from;
            const int count = std::max(1, static_cast<int>(std::ceil(delta.length() / 20.f)));
            for (int i = 1; i <= count; ++i)
            {
                const auto point = from + delta * (static_cast<float>(i) / count);
                bool contact = false;
                const bool mixed
                    = checkFootprint(surface, point, [&](const HazardObject& hazard, const ESM::RefNum& ref) {
                          if (plan.mTerrain.empty())
                          {
                              plan.mTerrain = hazard.mName;
                              plan.mStart = start;
                              plan.mGoal = path.back();
                              plan.mCell = player.getCell();
                              plan.mEffects = crossingEffects(player);
                          }
                          if (plan.mTerrain != hazard.mName)
                              return true;
                          if (ref.isSet()
                              && std::find(plan.mTerrainObjects.begin(), plan.mTerrainObjects.end(), ref)
                                  == plan.mTerrainObjects.end())
                              plan.mTerrainObjects.push_back(ref);
                          contact = true;
                          damage = std::max(damage, hazard.mDamagePerSecond);
                          return false;
                      });
                if (mixed)
                    return TerrainRoute::Unsafe;
                if (contact)
                {
                    clear = 0.f;
                    plan.mSpan += delta.length() / count;
                    continue;
                }
                if (plan.mTerrain.empty())
                    continue;
                clear += delta.length() / count;
                if (clear < radius * 2 || safe.mDeepWater(point))
                    continue;

                const auto entry = plan.mApproach.empty() ? start : plan.mApproach.back();
                std::deque<osg::Vec3f> detour;
                if (tryDetour)
                    detour = detourGround.detour(entry, point, [&](const osg::Vec3f& p) {
                        return (p - point).length() < 60.f && detourGround.connects(p, point);
                    });
                if (!detour.empty())
                {
                    plan.mApproach.insert(plan.mApproach.end(), detour.begin(), detour.end());
                    plan.mApproach.push_back(point);
                    plan.mApproach.insert(plan.mApproach.end(), it, path.end());
                    return TerrainRoute::Detour;
                }
                const auto& cls = player.getClass();
                if (cls.getWalkSpeed(player) <= 0.f || cls.getMaxSpeed(player) <= 0.f)
                    return TerrainRoute::Unsafe;
                plan.mSeconds = (plan.mSpan + radius * 2) / cls.getWalkSpeed(player);
                plan.mDamage = damage * plan.mSeconds;
                if (plan.mDamage >= cls.getCreatureStats(player).getHealth().getCurrent())
                    return TerrainRoute::Unsafe;
                plan.mPath.push_back(point);
                auto prev = entry;
                for (const auto& next : plan.mPath)
                {
                    if (!surface.connects(prev, next))
                        return TerrainRoute::Unsafe;
                    prev = next;
                }
                return TerrainRoute::Offer;
            }
            (plan.mTerrain.empty() ? plan.mApproach : plan.mPath).push_back(*it);
            from = *it;
        }
        return plan.mTerrain.empty() ? TerrainRoute::Clear : TerrainRoute::Unsafe;
    }

    TerrainRoute checkTerrain(const MWWorld::Ptr& player, const std::deque<osg::Vec3f>& path, CrossingPlan& plan)
    {
        auto& world = *MWBase::Environment::get().getWorld();
        return terrainFrom(
            player, walkSurface(world, player), player.getRefData().getPosition().asVec3(), path, plan, true);
    }

    std::optional<GapLanding> gapLanding(
        const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir, float jump, float airSpeed)
    {
        // CharacterController splits the launch between forward and up.
        // Leave margin for the first frame without air control, fatigue,
        // edge tolerance and one physics frame at either end of the flight.
        if (jump <= 0.f || airSpeed <= 0.f)
            return std::nullopt;
        const float impulse = jump * 0.707f;
        const float flight = 2 * impulse / Constants::GravityUnits;
        const float range = flight * (impulse + airSpeed);
        const float apex = impulse * flight / 4.f;
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        const float margin = radius + 0.12f * range;
        if (range > 900.f || range < 3 * radius || apex < 12.f)
            return std::nullopt;
        const osg::Vec3f side(dir.y(), -dir.x(), 0.f);
        const osg::Vec3f up(0, 0, surface.mHalf.z());
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        float first = 0.f;
        float last = 0.f;
        const auto end = start + dir * (range + margin);
        for (float d = 0.f; d <= range + margin; d += 8.f)
        {
            const auto p = start + dir * d;
            const auto lift = osg::Vec3f(0, 0, apex);
            // An unwalkable wall, door or raised tread isn't a gap.
            if (surface.mPhysics
                    .castSphere(
                        p + osg::Vec3f(0, 0, radius + 4.f), p + up * 2 + lift - osg::Vec3f(0, 0, radius), radius, mask)
                    .mHit)
                return std::nullopt;
            if (!surface.step(start, p, false))
            {
                if (d < radius || d > range - margin || last != 0.f)
                    return std::nullopt;
                if (first == 0.f)
                    first = d;
                continue;
            }
            if (first > 0.f && last == 0.f)
                last = d;
            for (float offset : { -radius, 0.f, radius })
            {
                const auto floor = surface.step(start, p + side * offset, false);
                if (!floor || std::abs(floor->z() - start.z()) > 4.f || onHazard(surface, *floor))
                    return std::nullopt;
            }
        }
        if (first == 0.f || last - first < radius)
            return std::nullopt;
        return GapLanding{ last - first, end };
    }

    std::optional<GapLanding> playerGap(
        const MWWorld::Ptr& player, const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir)
    {
        const auto& world = *MWBase::Environment::get().getWorld();
        const auto& cls = player.getClass();
        const auto& stats = cls.getCreatureStats(player);
        if (world.isSlowFalling(player) || world.isFlying(player) || world.isSwimming(player)
            || stats.getStance(MWMechanics::CreatureStats::Stance_Sneak))
            return std::nullopt;
        return gapLanding(surface, start, dir, cls.getJump(player), jumpAirSpeed(player));
    }

    std::optional<osg::Vec3f> takeoffFooting(const WalkSurface& surface, const osg::Vec3f& edge, const osg::Vec3f& lip)
    {
        // A setback from a sloping lip changes the height under the
        // player's feet. Find that support before checking the final step.
        const auto floor = surface.step(edge, edge, true);
        if (!floor || std::abs(floor->z() - lip.z()) > Constants::sStepSizeUp || !surface.connects(*floor, lip))
            return std::nullopt;
        return floor;
    }

    float takeoffRise(const WalkSurface& surface, const osg::Vec3f& edge)
    {
        // A rotating box stands on its uphill corner. Only count a rise
        // beyond a normal step if the same walkable slope continues all
        // the way from the centre to that corner. A raised sill or a wall
        // beside an otherwise flat launch must not increase the tolerance.
        constexpr int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap;
        const osg::Vec3f up(0, 0, MWPhysics::sGroundOffset);
        const auto floor = surface.mPhysics.castRay(edge + up, edge - up, mask);
        if (!floor.mHit || floor.mHitNormal.z() < std::cos(osg::DegreesToRadians(Constants::sMaxSlope)))
            return 0.f;
        osg::Vec3f uphill(-floor.mHitNormal.x(), -floor.mHitNormal.y(), 0.f);
        const float radius = std::hypot(surface.mHalf.x(), surface.mHalf.y());
        const float rise = radius * uphill.normalize() / floor.mHitNormal.z();
        if (rise + up.z() <= Constants::sStepSizeUp)
            return 0.f;
        auto previous = edge;
        for (const float fraction : { 0.5f, 1.f })
        {
            const auto toe = surface.step(previous, edge + uphill * (fraction * radius), false);
            if (!toe || std::abs(toe->z() - edge.z() - fraction * rise) > 2.f)
                return 0.f;
            previous = *toe;
        }
        return previous.z() - edge.z() + up.z();
    }

    bool clearWaterLanding(const WalkSurface& surface, const osg::Vec3f& lip, const osg::Vec3f& entry)
    {
        // The driver stops advancing within ten units of the entry point.
        // Sweep the full fall, including that tolerance and the far corners
        // of a rotating box. A pier can be well above the swim channel.
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        const float radius = std::hypot(surface.mHalf.x(), surface.mHalf.y()) + 10.f;
        const osg::Vec3f high(entry.x(), entry.y(), lip.z() + 2 * surface.mHalf.z() - radius);
        const osg::Vec3f low(entry.x(), entry.y(), entry.z() + radius);
        return !surface.mPhysics.castSphere(high, low, radius, mask).mHit;
    }

    static float groundSpeed(const MWWorld::Ptr& player)
    {
        const auto& cls = player.getClass();
        const auto& stats = cls.getCreatureStats(player);
        return stats.getStance(MWMechanics::CreatureStats::Stance_Run) ? cls.getRunSpeed(player)
                                                                       : cls.getWalkSpeed(player);
    }

    float jumpAirSpeed(const MWWorld::Ptr& player)
    {
        return groundSpeed(player) * MWMechanics::getAirMovementFactor(player);
    }

    namespace
    {
        constexpr float sillSetback = 14.f;
        constexpr float jumpMargin = 2.f;
    }

    bool hasDiveReserve(float distance, float speed, float breath, const CrossingEffect& breathing, float toTarget)
    {
        if (speed <= 0.f)
            return false;
        // Count the underwater leg in both directions. The time to the
        // target already includes the approach and the first dive.
        const float seconds = distance / speed;
        return breath > 2.f + 2 * seconds || breathing.covers(std::max(toTarget, 2.f + seconds) + seconds);
    }

    float sillReach(float jump)
    {
        // The probe measures from the floor. Physics holds the player's
        // feet above that surface, including at the start of the jump.
        return jump * jump / (2 * Constants::GravityUnits) + MWPhysics::sGroundOffset + Constants::sStepSizeUp
            - jumpMargin;
    }

    float rimJumpReach(float jump, float physicsStep)
    {
        // A live jump can still report ground on the second physics
        // tick. Gravity advances but that tick contributes no lift.
        // The discrete solver normally gains half a tick over the
        // continuous apex. Reserve the other half at an exposed rim.
        return sillReach(jump) - 0.5f * jump * physicsStep;
    }

    SillJump measureSillJump(const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir, float sill,
        float jump, float airSpeed, float physicsStep)
    {
        // A standing jump needs time to cover the setback before the
        // apex. Keep the usual step clearance on lower obstacles.
        const float apex = jump * jump / (2 * Constants::GravityUnits);
        // Walking can finish closer to a raised edge than planned.
        // Pushing into the wall too early can cost the last fraction
        // of a standing jump. Only adjust timing, never clearance.
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        const auto probe = start + osg::Vec3f(0, 0, sill - Constants::sStepSizeUp / 2);
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        const auto wall = surface.mPhysics.castRay(probe, probe + dir * (radius + sillSetback), mask);
        const float speed = std::max(airSpeed, 1.f);
        // Keep one extra tick for interpolation of the launch position.
        const float setback = wall.mHit
            ? std::clamp((wall.mHitPos - probe) * dir - radius + speed * physicsStep, sillSetback / 2, sillSetback)
            : sillSetback;
        return { sill, apex, setback / speed, physicsStep };
    }

    float SillJump::updateAdvanceHeight(float frameStep)
    {
        // The player can keep rising for two frames between pressing
        // forward and seeing horizontal motion. A slow takeoff frame
        // alone can start the push too soon. Average the bounded delays
        // during the ascent, keeping the original clearance and speed.
        const float delay = std::clamp(2 * frameStep, 1.5f * mPhysicsStep, 4 * mPhysicsStep);
        ++mFrames;
        mMeanDelay += (delay - mMeanDelay) / static_cast<float>(mFrames);
        // Several slow frames late in the rise can carry the player
        // through the whole window for moving forward. Account for a
        // sustained slowdown without reacting to one isolated frame.
        mDelay = std::max(mMeanDelay, std::min(delay, mPreviousDelay));
        mPreviousDelay = delay;
        const float travel = mTravelTime + mDelay;
        const float lead = std::min(0.5f * Constants::GravityUnits * travel * travel, 0.5f * mApex);
        return std::min(mHeight - Constants::sStepSizeUp + jumpMargin, mApex - jumpMargin - lead);
    }

    bool ChannelClearance::blocked(const WalkSurface& land, const osg::Vec3f& feet, float level) const
    {
        if (feet.z() >= level)
            return false;
        // Check a swimmer from the ankles to just above the head. Wading,
        // Water Walking and flight still need standing room above the surface.
        // Keep checking underwater obstacles even with temporary effects.
        const bool deep = feet.z() <= level - mDepth;
        const float radius = std::max(land.mHalf.x(), land.mHalf.y());
        const float clearance = radius + (feet.z() < level - Constants::sStepSizeUp ? mExtra : 0.f);
        // A wader stands on the bottom. Only Water Walking or flight
        // puts the feet at the waterline in shallow water.
        const float base = mStanding ? level : std::max(feet.z(), level - mDepth) + 4.f;
        const float top = base + 2 * land.mHalf.z();
        const float bottom = deep ? feet.z() + 4.f : base + Constants::sStepSizeUp;
        const osg::Vec3f low(feet.x(), feet.y(), bottom + clearance);
        const osg::Vec3f high(feet.x(), feet.y(), top - clearance);
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        if (land.mPhysics.castSphere(low, high, clearance, mask).mHit)
            return true;
        // A fixed box can catch an overhang at the very top or
        // a submerged support at the edge of a shallow bank.
        // The height map already supports the walker's feet. A
        // sloped shore can touch an uphill corner, but cannot
        // overhang it. Sweep for solid objects and doors here.
        if (mBox)
        {
            constexpr int objects = MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door;
            const float pad = std::max(2.f, mExtra);
            for (float x : { -land.mHalf.x(), land.mHalf.x() })
                for (float y : { -land.mHalf.y(), land.mHalf.y() })
                {
                    const osg::Vec3f foot(feet.x() + x, feet.y() + y, feet.z() + Constants::sStepSizeUp);
                    const osg::Vec3f head(foot.x(), foot.y(), top);
                    if (!land.mPhysics.castSphere(foot, head, pad, objects).mHit)
                        continue;
                    // A mesh can itself form a sloping bank. Raise the
                    // uphill corner only for walkable support on the same
                    // object, then sweep for obstructions above it.
                    const auto bank = land.mPhysics.castRay(head, { foot.x(), foot.y(), feet.z() }, objects);
                    const float slope = osg::DegreesToRadians(Constants::sMaxSlope);
                    if (!bank.mHit || bank.mHitNormal.z() < std::cos(slope)
                        || bank.mHitPos.z() - feet.z() > std::hypot(x, y) * std::tan(slope))
                        return true;
                    const osg::Vec3f tolerance(0, 0, 2.f);
                    const auto centre = land.mPhysics.castRay(feet + tolerance, feet - tolerance, objects);
                    if (!centre.mHit || centre.mHitObject != bank.mHitObject)
                        return true;
                    const auto above = bank.mHitPos + osg::Vec3f(0, 0, (pad + 1.f) / std::cos(slope));
                    if (land.mPhysics.castSphere(above, head, pad, objects).mHit)
                        return true;
                }
        }
        return false;
    }

    CrossingEffects crossingEffects(const MWWorld::Ptr& player)
    {
        const auto& stats = player.getClass().getCreatureStats(player);
        const auto read = [&](const ESM::RefId& id) {
            const auto value = stats.getMagicEffects().getOrDefault(id);
            CrossingEffect result{ value.getMagnitude() };
            if (!result.active() || value.getBase() > 0)
                return result;

            float remaining = 0.f;
            for (const auto& spell : stats.getActiveSpells())
                for (const auto& effect : spell.getEffects())
                {
                    if (effect.mEffectId != id || !(effect.mFlags & ESM::ActiveEffect::Flag_Applied)
                        || effect.mMagnitude <= 0.f)
                        continue;
                    if (effect.mDuration < 0.f)
                        return result;
                    remaining = std::max(remaining, effect.mTimeLeft);
                }
            result.mSeconds = remaining;
            return result;
        };
        CrossingEffects effects{ read(ESM::MagicEffect::SlowFall), read(ESM::MagicEffect::Levitate),
            read(ESM::MagicEffect::WaterWalking), read(ESM::MagicEffect::WaterBreathing),
            read(ESM::MagicEffect::Jump) };
        if (!MWBase::Environment::get().getWorld()->isFlying(player))
            effects.mLevitate = {};
        return effects;
    }

    bool CrossingEffects::hasTimedEffect() const
    {
        const auto timed
            = [](const CrossingEffect& effect) { return effect.active() && std::isfinite(effect.mSeconds); };
        return timed(mSlowFall) || timed(mLevitate) || timed(mWaterWalking) || timed(mWaterBreathing) || timed(mJump);
    }

    bool CrossingEffects::lostProtection(const CrossingEffects& now, float seconds, float descent, float remaining,
        float toLanding) const
    {
        return (descent > 0.f && mSlowFall.covers(descent) && !now.mSlowFall.covers(toLanding))
            || (mLevitate.covers(seconds) && !now.mLevitate.covers(remaining))
            || (mWaterWalking.covers(seconds) && !now.mWaterWalking.covers(remaining))
            || (mWaterBreathing.covers(seconds) && !now.mWaterBreathing.covers(remaining))
            || (mJump.covers(seconds) && !now.mJump.covers(remaining));
    }

    bool CrossingEffects::matches(const CrossingEffects& other, float seconds, float elapsed, float descent) const
    {
        // The warning pauses the clock. During movement a change in coverage
        // matters, but an ordinary frame of countdown on a long spell is fine.
        const auto same = [elapsed](const CrossingEffect& a, const CrossingEffect& b, float seconds) {
            return a.mMagnitude == b.mMagnitude && std::isfinite(a.mSeconds) == std::isfinite(b.mSeconds)
                && a.covers(seconds) == b.covers(std::max(0.f, seconds - elapsed)) && b.mSeconds <= a.mSeconds + 0.1f;
        };
        return same(mSlowFall, other.mSlowFall, descent > 0.f ? descent : seconds)
            && same(mLevitate, other.mLevitate, seconds) && same(mWaterWalking, other.mWaterWalking, seconds)
            && same(mWaterBreathing, other.mWaterBreathing, seconds) && same(mJump, other.mJump, seconds);
    }

    WalkBlockage::Type Crossing::stallReason() const
    {
        if (!mCommitted)
            return WalkBlockage::Type::ApproachStalled;
        if (mPlan.mDepth > 0.f && mPlan.mPath.size() <= mPlan.divePoints())
            return WalkBlockage::Type::DiveStalled;
        if (mPlan.mWater > 0.f && mPlan.mDrop == 0.f)
            return WalkBlockage::Type::WaterStalled;
        return WalkBlockage::Type::Stalled;
    }

    bool Crossing::settled(const osg::Vec3f& moved, float dt)
    {
        // A single slow frame is not proof of rest. Movement issued on
        // the previous frame may not yet have reached physics.
        mRestTime += dt;
        mStall = moved.length2() < 0.0001f ? mStall + std::min(dt, 0.1f) : 0.f;
        if (mStall < 0.2f)
            return false;
        mRestTime = mStall = 0.f;
        return true;
    }

    bool Crossing::withinDescent(const osg::Vec3f& position, float radius) const
    {
        if (!mCommitted || mPlan.mDrop <= 0.f || mPlan.mPath.empty())
            return false;
        // The announced drop ends at the waterline. The player's feet
        // travel farther before physics switches to swimming. Only allow
        // that extra depth inside the checked approach to the entry point.
        const auto& landing = mPlan.mPath.front();
        const float floor = mPlan.mWater > 0.f ? landing.z() : mTakeoff.z() - mPlan.mDrop;
        if (position.z() < floor - MWPhysics::sStepSizeDown)
            return false;
        auto along = landing - mTakeoff;
        along.z() = 0.f;
        const float length = along.normalize();
        auto offset = position - mTakeoff;
        offset.z() = 0.f;
        offset -= along * std::clamp(offset * along, 0.f, length);
        return offset.length2() <= radius * radius;
    }

    float CrossingPlan::diveDistance() const
    {
        if (mDepth <= 0.f || mPath.empty())
            return mDepth;
        const auto first = mPath.size() - std::min(divePoints(), mPath.size());
        auto previous = first == 0 ? mStart : mPath[first - 1];
        float length = 0.f;
        for (auto i = first; i < mPath.size(); ++i)
        {
            length += (mPath[i] - previous).length();
            previous = mPath[i];
        }
        return std::max(mDepth, length);
    }

    bool CrossingPlan::atStart(const MWWorld::CellStore* cell, const osg::Vec3f& pos) const
    {
        return mCell == cell && (mStart - pos).length2() < 4.f;
    }

    bool CrossingPlan::sameLaunch(const osg::Vec3f& lip, const osg::Vec3f& direction) const
    {
        return (mLip - lip).length2() < 4.f && (mDirection - direction).length2() < 0.0001f;
    }

    WalkBlockage::Type CrossingPlan::confirmationFailure(const CrossingPlan& other) const
    {
        using Reason = WalkBlockage::Type;
        const auto near = [](const osg::Vec3f& a, const osg::Vec3f& b) { return (a - b).length2() < 4.f; };
        const auto sameLength = [](float a, float b) { return std::abs(a - b) < 2.f; };
        if (!atStart(other.mCell, other.mStart))
            return Reason::PositionChanged;
        if (!near(mGoal, other.mGoal))
            return Reason::TargetChanged;
        if (!mEffects.matches(other.mEffects, mSeconds, 0.f, mDescentSeconds))
            return Reason::EffectChanged;
        if (mTerrain != other.mTerrain || mTerrainObjects != other.mTerrainObjects || !sameLength(mSpan, other.mSpan))
            return Reason::TerrainChanged;
        if (!sameLaunch(other.mLip, other.mDirection) || mSlopeStart != other.mSlopeStart
            || mBankStep != other.mBankStep || mDescentAim != other.mDescentAim || mRim != other.mRim
            || mFurther.mCount != other.mFurther.mCount || mDropsToWater != other.mDropsToWater
            || !sameLength(mSill, other.mSill) || !sameLength(mTakeoffRise, other.mTakeoffRise))
            return Reason::TakeoffChanged;
        if (mIndirect != other.mIndirect
            || !std::equal(mApproach.begin(), mApproach.end(), other.mApproach.begin(), other.mApproach.end(), near))
            return Reason::ApproachChanged;
        if (mSlope != other.mSlope || mSlopeLanding != other.mSlopeLanding || !sameLength(mDrop, other.mDrop)
            || !sameLength(mGap, other.mGap)
            || (mDrop > 0.f && !mPath.empty() && !other.mPath.empty() && !near(mPath.front(), other.mPath.front())))
            return Reason::LandingChanged;
        if (mResume != other.mResume || !sameLength(mWater, other.mWater) || !sameLength(mDepth, other.mDepth)
            || mDiveTurns != other.mDiveTurns || mPassage != other.mPassage)
            return Reason::ChannelChanged;
        if (!std::equal(mPath.begin(), mPath.end(), other.mPath.begin(), other.mPath.end(), near))
        {
            if (!mTerrain.empty())
                return Reason::TerrainChanged;
            return mWater > 0.f || mDepth > 0.f ? Reason::ChannelChanged : Reason::LandingChanged;
        }

        // Even if the effect itself has not changed, a slower crossing
        // can now last longer than the spell the player heard about.
        const auto& effects = other.mEffects;
        const auto descent
            = [](const CrossingPlan& p) { return p.mDescentSeconds > 0.f ? p.mDescentSeconds : p.mSeconds; };
        if (!(std::abs(mDamage - other.mDamage) < 0.1f) || !(std::abs(mFurther.mDamage - other.mFurther.mDamage) < 0.1f)
            || effects.mSlowFall.covers(descent(*this)) != effects.mSlowFall.covers(descent(other)))
            return Reason::RiskChanged;
        for (const auto* effect :
            { &effects.mLevitate, &effects.mJump, &effects.mWaterWalking, &effects.mWaterBreathing })
            if (effect->covers(mSeconds) != effect->covers(other.mSeconds))
                return Reason::RiskChanged;
        return Reason::None;
    }

    std::string describeCrossing(const CrossingPlan& plan, bool details, float health)
    {
        const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Interface");
        std::string text;
        const auto distance = [&](std::string_view key, float units) {
            text += l10n->formatMessage(key, { "distance" }, { L10n::toUnicode(formatDistance(units)) }) + " ";
        };
        const auto damage = [&] {
            text += l10n->formatMessage(plan.mSlopeStart ? "CrossingSlopeRisk" : "CrossingDamage", { "health" },
                        { static_cast<int>(std::ceil(plan.mDamage)) })
                + " ";
        };
        const auto terrain = [&] {
            text += l10n->formatMessage("CrossingTerrain", { "name", "distance", "damage", "health" },
                        { L10n::toUnicode(plan.mTerrain), L10n::toUnicode(formatDistance(plan.mSpan)),
                            static_cast<int>(std::ceil(plan.mDamage)), static_cast<int>(std::floor(health)) })
                + " ";
            if (details)
                text += l10n->formatMessage("CrossingTerrainUncertainty", {}) + " ";
        };
        const auto onwardDamage = [&] {
            if (plan.mFurther.mDamage > 0.f)
                text
                    += l10n->formatMessage(plan.mFurther.mCount > 1 ? "CrossingTerraceDamage" : "CrossingFurtherDamage",
                           { "health" }, { static_cast<int>(std::ceil(plan.mFurther.mDamage)) })
                    + " ";
        };
        // A short drop or swim can start at the far end of a much
        // longer walk. Tell the player before they accept that walk.
        const float approach = remainingWalkDistance(plan.mStart, plan.mApproach);
        if (!plan.mEffects.mLevitate.active() && longWalkDetour((plan.mGoal - plan.mStart).length(), approach))
            distance("CrossingLongApproach", approach);
        else if (details && plan.mIndirect)
            distance("CrossingApproach", approach);
        if (!details)
        {
            if (!plan.mTerrain.empty())
                terrain();
            else if (plan.mGap > 0.f)
                distance("CrossingGapBrief", plan.mGap);
            else if (plan.mDrop > 0.f)
            {
                if (plan.mWater > 0.f)
                    distance("CrossingWaterDropBrief", plan.mDrop);
                else if (plan.mDropsToWater)
                    distance("CrossingTerraceBrief", plan.mDrop);
                else if (plan.mFurther.mCount > 1)
                    text += l10n->formatMessage("CrossingManyDropsBrief", { "count", "distance" },
                                { static_cast<int>(plan.mFurther.mCount + 1),
                                    L10n::toUnicode(formatDistance(plan.mDrop)) })
                        + " ";
                else
                    distance(plan.mFurther.mCount ? "CrossingFirstDropBrief" : "CrossingDropBrief", plan.mDrop);
                if (plan.mSill > 0.f && !plan.mEffects.mLevitate.active())
                    text += l10n->formatMessage("CrossingJumpBrief", {}) + " ";
                const auto& slow = plan.mEffects.mSlowFall;
                if (slow.active() && !slow.covers(plan.mDescentSeconds) && !plan.mEffects.mLevitate.active())
                    text += l10n->formatMessage("CrossingSlowFallBrief", {}) + " ";
                if (plan.mDamage > 0.f)
                    damage();
                // The next drop will have a separate decision, but it
                // can already be too late to turn back after this one.
                onwardDamage();
            }
            else if (plan.mWater > 0.f)
                distance("CrossingWaterBrief", plan.mWater);
            if (plan.mPassage)
                distance("CrossingPassageBrief", plan.diveDistance());
            else if (plan.mDepth > 0.f)
                distance("CrossingDiveBrief", plan.mDepth);
            return text + l10n->formatMessage("CrossingBriefChoice", {});
        }
        const auto effect = [&](const CrossingEffect& active, std::string_view key, float duration = 0.f) {
            if (!active.active())
                return;
            text += l10n->formatMessage(key, {}) + " ";
            if (std::isfinite(active.mSeconds))
            {
                text += l10n->formatMessage("CrossingSeconds", { "seconds" }, { static_cast<int>(active.mSeconds) })
                    + " ";
                if (!active.covers(duration > 0.f ? duration : plan.mSeconds))
                    text += l10n->formatMessage("CrossingMayExpire", {}) + " ";
            }
        };
        if (plan.mSill > 0.f)
            distance(plan.mEffects.mLevitate.active() ? "CrossingFlySill" : "CrossingSill", plan.mSill);
        if (plan.mGap > 0.f)
            distance("CrossingGap", plan.mGap);
        if (plan.mDrop > 0.f)
        {
            if (plan.mEffects.mLevitate.active())
                distance(plan.mWater > 0.f ? "CrossingFlyDown" : "CrossingFlyLand", plan.mDrop);
            else
                distance(plan.mSlope        ? "CrossingSlope"
                        : plan.mWater > 0.f ? "CrossingPlunge"
                                            : "CrossingDrop",
                    plan.mDrop);
            effect(plan.mEffects.mSlowFall, "CrossingSlowFall", plan.mDescentSeconds);
        }
        if (plan.mDrop > 0.f || plan.mGap > 0.f)
            effect(plan.mEffects.mJump, "CrossingJump");
        effect(plan.mEffects.mLevitate, "CrossingLevitate");
        if (plan.mDrop > 0.f && plan.mDamage > 0.f)
            damage();
        if (plan.mFurther.mCount)
        {
            if (plan.mDropsToWater || plan.mFurther.mCount > 1)
                text += l10n->formatMessage(plan.mDropsToWater ? "CrossingTerraces" : "CrossingFurtherDescents",
                            { "count" }, { static_cast<int>(plan.mFurther.mCount) })
                    + " ";
            else
                text += l10n->formatMessage("CrossingFurtherDescent", {}) + " ";
            onwardDamage();
        }
        if (!plan.mTerrain.empty())
            terrain();
        if (plan.mWater > 0.f || plan.mDepth > 0.f)
        {
            effect(plan.mEffects.mWaterWalking, "CrossingWaterWalking");
            if (plan.mWater > 0.f)
                distance(plan.mEffects.mLevitate.active()      ? "CrossingFly"
                        : plan.mEffects.mWaterWalking.active() ? "CrossingWalk"
                                                               : "CrossingSwim",
                    plan.mWater);
            if (plan.mPassage)
                text += l10n->formatMessage(plan.mDiveTurns ? "CrossingPassage" : "CrossingDirectSwim",
                            { "depth", "distance" },
                            { L10n::toUnicode(formatDistance(plan.mDepth)),
                                L10n::toUnicode(formatDistance(plan.diveDistance())) })
                    + " ";
            else if (plan.mDepth > 0.f)
                distance("CrossingDive", plan.mDepth);
            else
                text += l10n->formatMessage("CrossingShore", {}) + " ";
            effect(plan.mEffects.mWaterBreathing, "CrossingWaterBreathing");
            if (!plan.mPassage)
                text += l10n->formatMessage("CrossingSubmersion", {}) + " ";
        }
        text += l10n->formatMessage("CrossingChoice", {});
        return text;
    }

    namespace
    {
        constexpr int ground = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap;
        constexpr int solid = ground | MWPhysics::CollisionType_Door;
        constexpr auto amphibious = DetourNavigator::Flag_walk | DetourNavigator::Flag_swim;

        float horizontal(const osg::Vec3f& delta)
        {
            return std::hypot(delta.x(), delta.y());
        }

        float swimSpeed(const MWWorld::Ptr& player)
        {
            const auto& cls = player.getClass();
            const auto& stats = cls.getCreatureStats(player);
            const float speed = cls.getSwimSpeed(player);
            // At rest getSwimSpeed uses the walking base even with Run
            // selected. Once moving an NPC uses exactly the same swimming
            // multiplier on its run speed. Use the requested stance for
            // both estimates, without changing how the player moves.
            if (cls.isNpc() && stats.getStance(MWMechanics::CreatureStats::Stance_Run)
                && !MWBase::Environment::get().getMechanicsManager()->isRunning(player))
            {
                const float walk = cls.getWalkSpeed(player);
                if (walk > 0.f)
                    return speed * (cls.getRunSpeed(player) / walk);
            }
            return speed;
        }

        bool canDive(const MWWorld::Ptr& player, const CrossingPlan& plan)
        {
            if (plan.mDepth <= 0.f)
                return true;
            const auto& cls = player.getClass();
            const auto& stats = cls.getNpcStats(player);
            const float speed = plan.mEffects.mLevitate.active() ? cls.getMaxSpeed(player) : swimSpeed(player);
            // Leave time to surface again. The trip along the channel is
            // made at the waterline and does not use this breath reserve.
            return hasDiveReserve(plan.diveDistance(), speed, stats.getTimeToStartDrowning(),
                plan.mEffects.mWaterBreathing, plan.mSeconds);
        }

        // Every route still needs a real destination. In particular a projected
        // navmesh point on another level is not a landing or access to a door.
        struct Planner
        {
            MWBase::World& mWorld;
            const MWWorld::Ptr& mPlayer;
            const WalkSurface& mLand;
            const WalkReach& mReachable;
            osg::Vec3f mEnd;
            float mDepth;
            float mRadius;
            // Share one local search across all candidate water landings.
            int mDescentDetourBudget = 512;
            osg::BoundingBox mBounds;
            JourneyStats* mStats = nullptr;
            std::vector<CrossingPlan> mDepartures;
            std::vector<std::deque<osg::Vec3f>> mChannels;
            mutable std::optional<ESM::ExteriorCellLocation> mLastCell;
            mutable std::optional<float> mLastWater;

            std::optional<float> waterInScene(const osg::Vec3f& p) const
            {
                const auto* cell = mPlayer.getCell()->getCell();
                if (!cell->isExterior())
                    return waterLevelAt(mPlayer, p);

                // An unloaded cell can have a water level but no collision
                // geometry. Never infer clear water from missing physics.
                // Cache only for the lifetime of this synchronous proposal.
                const auto location = ESM::positionToExteriorCellLocation(p.x(), p.y(), cell->getWorldSpace());
                if (mLastCell != location)
                {
                    mLastCell = location;
                    mLastWater.reset();
                    for (const auto* active : mWorld.getActiveCells())
                    {
                        const auto* other = active->getCell();
                        if (other->isExterior() && other->getExteriorCellLocation() == location)
                        {
                            if (other->hasWater())
                                mLastWater = active->getWaterLevel();
                            break;
                        }
                    }
                }
                return mLastWater;
            }

            std::deque<osg::Vec3f> route(
                const osg::Vec3f& from, const osg::Vec3f& to, DetourNavigator::Flags flags, float waterCost = 1.f) const
            {
                MWMechanics::PathFinder path;
                DetourNavigator::AreaCosts costs;
                costs.mWater = waterCost;
                path.buildPathByNavMesh(mPlayer, from, to, mWorld.getPathfindingAgentBounds(mPlayer), flags, costs, 0.f,
                    MWMechanics::PathType::Partial);
                return path.getPath();
            }

            bool clearDive(const osg::Vec3f& from, const osg::Vec3f& end) const
            {
                const osg::Vec3f up(0, 0, mLand.mHalf.z());
                const osg::Vec3f offset(0, 0, mLand.mHalf.z() - mRadius);
                return !mLand.mPhysics.castSphere(from + up, end + up, mRadius, solid).mHit
                    && !mLand.mPhysics.castSphere(from + up + offset, end + up + offset, mRadius, solid).mHit
                    && !mLand.mPhysics.castSphere(from + up - offset, end + up - offset, mRadius, solid).mHit;
            }

            // A submerged shortcut can cross a cell boundary with a different
            // water level. Keep the whole sweep in loaded, swimmable water.
            bool clearPassage(const osg::Vec3f& from, const osg::Vec3f& end) const
            {
                if (!mLand.mDeepWater(end) || !mLand.mPhysics.isActorPathClear(mPlayer, from, end))
                    return false;
                const auto delta = end - from;
                const int samples = std::max(1, static_cast<int>(std::ceil(horizontal(delta) / mRadius)));
                for (int i = 1; i < samples; ++i)
                    if (!mLand.mDeepWater(from + delta * (static_cast<float>(i) / samples)))
                        return false;
                return true;
            }

            enum class Dive
            {
                Nearby,
                Diagonal,
                Passage,
            };

            // An object's origin or the nearest face of a submerged door may
            // be buried. From each surface position try an angled approach
            // and a vertical one, stopping as soon as the target is in reach.
            std::optional<osg::Vec3f> diveTo(const osg::Vec3f& from, Dive mode = Dive::Nearby) const
            {
                const float reach = std::max(64.f, mWorld.getMaxActivationDistance());
                if (!mLand.mDeepWater(from))
                    return std::nullopt;
                auto goal = mEnd;
                const auto level = waterInScene(goal);
                if (!level)
                    return std::nullopt;
                goal.z() = *level - mDepth;
                if (mBounds.valid())
                {
                    goal.x() = std::clamp(from.x(), mBounds.xMin(), mBounds.xMax());
                    goal.y() = std::clamp(from.y(), mBounds.yMin(), mBounds.yMax());
                }
                // A ledge or piling above the target may keep the swimmer
                // outside activation range at the surface. During the graph
                // search also try a short diagonal dive underneath. The end
                // must pass the same activation, sweep and breath checks.
                const float offset = horizontal(from - goal);
                if (mode != Dive::Passage && offset > reach + (mode == Dive::Diagonal ? 4 * mRadius : 0.f))
                    return std::nullopt;
                const float height = mBounds.valid() ? std::max(0.f, mBounds.zMax() - goal.z()) : 0.f;
                const auto probe = [&](const osg::Vec3f& to) -> std::optional<osg::Vec3f> {
                    auto delta = to - from;
                    const float length = delta.normalize();
                    for (float back = std::min(length, reach - 12.f + height);; back = std::max(0.f, back - 16.f))
                    {
                        const auto end = to - delta * back;
                        // A longer dive along a blocked ray cannot be clear.
                        // At a slant the bottom edge can catch the
                        // shelf even when the three spheres clear it.
                        if (!(mode == Dive::Nearby ? clearDive(from, end) : clearPassage(from, end)))
                        {
                            if (mStats)
                                ++mStats->mDiveBlocked;
                            return std::nullopt;
                        }
                        if (mLand.mDeepWater(end) && mReachable(end))
                            return end;
                        if (back == 0.f)
                        {
                            if (mStats)
                                ++mStats->mDiveOutOfReach;
                            return std::nullopt;
                        }
                    }
                };
                if (const auto end = probe(goal))
                    return end;
                if (offset < 1.f || offset > reach)
                    return std::nullopt;
                return probe({ from.x(), from.y(), goal.z() });
            }

            bool connects(const osg::Vec3f& pos) const
            {
                return mDepth > 0.f ? diveTo(pos).has_value() : mReachable(pos);
            }

            // Walk and swim polygons can pass *under* a jetty. Check the actual
            // channel including headroom at the waterline for Water Walking.
            WalkSurface channel(float extra = 0.f) const
            {
                auto surface = mLand;
                const float depth = 2 * mWorld.getHalfExtents(mPlayer, true).z()
                    * mWorld.getStore().get<ESM::GameSetting>().find("fSwimHeightScale")->mValue.getFloat();
                surface.mWaterFloor = [this, depth](const osg::Vec3f& p) -> std::optional<float> {
                    const auto level = waterInScene(p);
                    return level ? std::optional<float>(*level - depth) : std::nullopt;
                };
                const bool box
                    = mWorld.getPathfindingAgentBounds(mPlayer).mShapeType == DetourNavigator::CollisionShapeType::Aabb;
                const ChannelClearance clearance{ depth, extra, box,
                    mWorld.isFlying(mPlayer)
                        || mPlayer.getClass()
                                .getCreatureStats(mPlayer)
                                .getMagicEffects()
                                .getOrDefault(ESM::MagicEffect::WaterWalking)
                                .getMagnitude()
                            > 0.f };
                surface.mDeepWater = [this, clearance](const osg::Vec3f& p) {
                    const auto level = waterInScene(p);
                    return level && clearance.blocked(mLand, p, *level);
                };
                return surface;
            }

            // The shallows at the foot of a short ledge can be too steep
            // for a walking sample, yet too close to the waterline to be a
            // fall. Check the whole transition down to swimming depth. It
            // still consumes a water crossing and never authorizes a jump.
            std::optional<osg::Vec3f> stepIn(const osg::Vec3f& edge, const osg::Vec3f& heading) const
            {
                const auto water = waterInScene(edge);
                if (!water || edge.z() - *water > Constants::sStepSizeUp || mLand.mDeepWater(edge)
                    || !mLand.canLandFrom(edge, edge))
                    return std::nullopt;
                const auto wet = channel();
                const auto stride = mRadius * 0.5f;
                const osg::Vec3f chest(0, 0, mLand.mHalf.z());
                const osg::Vec3f head(0, 0, 2 * mLand.mHalf.z() - mRadius);
                auto previous = edge;
                auto body = edge;
                float back = edge.z();
                unsigned afloat = 0;
                for (int i = 1; i <= 16; ++i)
                {
                    auto point = edge + heading * (stride * i);
                    const auto plane = wet.mWaterFloor(point);
                    if (!plane || waterInScene(point) != water)
                        return std::nullopt;
                    const osg::Vec3f high(point.x(), point.y(), previous.z() + Constants::sStepSizeUp);
                    const osg::Vec3f low(point.x(), point.y(), *plane);
                    const auto floor = mLand.mPhysics.castRay(high, low, solid);
                    point.z() = floor.mHit ? floor.mHitPos.z() : *plane;
                    // Do not pass an intervening sill or a damaging floor
                    // under cover of the water approval.
                    if (point.z() > previous.z() + 4.f || onHazard(mLand, point))
                        return std::nullopt;
                    // The rear foot still rests on the higher tread until
                    // the body is clear. Sweep both chest and head along
                    // the resulting trajectory, including the descent.
                    auto next = point;
                    next.z() = std::max({ point.z(), previous.z(), back });
                    if (mLand.mPhysics.castSphere(body + chest, next + chest, mRadius, solid).mHit
                        || mLand.mPhysics.castSphere(body + head, next + head, mRadius, solid).mHit)
                        return std::nullopt;
                    back = previous.z();
                    previous = point;
                    body = next;
                    if (floor.mHit)
                    {
                        if (afloat)
                            return std::nullopt;
                        continue;
                    }
                    if (++afloat >= 3 && wet.step(point, point, true))
                        return point;
                }
                return std::nullopt;
            }

            // The last full stance and the swimmable opening can be
            // narrower than the grid. Try a short adjustment along the
            // bank only when open water is actually within one step-in.
            std::optional<osg::Vec3f> bankEntry(
                const osg::Vec3f& from, const osg::Vec3f& edge, const osg::Vec3f& dir, osg::Vec3f& lip) const
            {
                const auto check = [&](const osg::Vec3f& at) -> std::optional<osg::Vec3f> {
                    const auto footing = mLand.step(lip, at, true);
                    if (!footing || !mLand.connects(from, *footing) || onHazard(mLand, *footing))
                        return {};
                    const auto entry = stepIn(*footing, dir);
                    if (entry)
                        lip = *footing;
                    return entry;
                };
                if (auto entry = check(edge))
                    return entry;
                constexpr unsigned maxAdjustments = 320;
                if (!mStats || mStats->mEntries || mDepth <= 0.f || mStats->mBankSteps)
                    return {};
                if (mStats->mBankAdjustments >= maxAdjustments)
                {
                    mStats->mLimited = true;
                    return {};
                }
                const auto wet = channel();
                auto end = edge + dir * (8 * mRadius);
                const auto level = wet.mWaterFloor(end);
                if (!level)
                    return {};
                end.z() = *level;
                if (!wet.step(end, end, true))
                    return {};

                const auto along = dir * (mRadius * 0.25f);
                const osg::Vec3f side(-along.y(), along.x(), 0.f);
                for (const auto& offset : { side, -side, along, -along, side + along, side - along, along - side,
                         -along - side, side * 2.f, side * -2.f })
                {
                    if (mStats->mBankAdjustments == maxAdjustments)
                        break;
                    ++mStats->mBankAdjustments;
                    if (auto entry = check(edge + offset))
                        return entry;
                }
                return {};
            }

            bool water(CrossingPlan& plan, const osg::Vec3f& from, const CrossingPlan* offered = nullptr)
            {
                // The shortest swim can pass under a low pier. From land,
                // try a route that spends longer on shore and enters farther
                // along the coast. Both guides must pass the same probes.
                const bool recheck = offered && !offered->mWaterGuide.empty();
                std::optional<CrossingPlan> best;
                float bestCost = std::numeric_limits<float>::max();
                for (float waterCost : { 1.f, 3.f })
                {
                    if (waterCost > 1.f && plan.mDrop > 0.f)
                        break;
                    // An updated mesh can lose the connection that supplied
                    // the guide. Check the original channel and destination
                    // against the live world even if a new query falls short.
                    const auto path = recheck ? offered->mWaterGuide : route(from, mEnd, amphibious, waterCost);
                    if (path.empty() || (best && path == best->mWaterGuide) || !connects(path.back()))
                    {
                        if (plan.mDrop <= 0.f && !best)
                            Log(Debug::Info) << std::dec << "[a11y] autowalk channel cost=" << waterCost
                                             << " points=" << path.size() << " check=target shortfall="
                                             << (path.empty() ? (from - mEnd).length() : (path.back() - mEnd).length());
                        if (recheck)
                        {
                            Log(Debug::Info) << "[a11y] autowalk could not recheck crossing check=channel-target";
                            return false;
                        }
                        continue;
                    }
                    for (const float margin : { 12.f, 6.f, 0.f })
                    {
                        auto candidate = plan;
                        const bool followed = followChannel(candidate, from, path, margin);
                        if (followed && (candidate.mDepth > 0.f || onward(candidate.mPath.back())))
                        {
                            if (candidate.mDrop == 0.f)
                                candidate.mWaterGuide = path;
                            // For a long swim compare the actual coast route
                            // too. Spend more distance on land when doing so
                            // saves time in the water and reduces fatigue.
                            float cost = candidate.mWater * 1.5f;
                            auto previous = from;
                            for (const auto& wp : candidate.mApproach)
                            {
                                cost += (wp - previous).length();
                                previous = wp;
                            }
                            if (cost < bestCost)
                            {
                                best = std::move(candidate);
                                bestCost = cost;
                            }
                            break;
                        }
                        // An incomplete walk beyond the water does not
                        // invalidate the measured way across. Keep distinct
                        // exits for the mixed search, including any turns
                        // around obstructions in the original mesh guide.
                        if (followed && !recheck && plan.mDrop == 0.f && mDepth == 0.f
                            && std::none_of(mChannels.begin(), mChannels.end(), [&](const auto& checked) {
                                   return (checked.back() - candidate.mPath.back()).length() < mRadius;
                               }))
                        {
                            auto& guide = mChannels.emplace_back(candidate.mApproach);
                            guide.insert(guide.end(), candidate.mPath.begin(), candidate.mPath.end());
                        }
                        if (plan.mDrop <= 0.f && margin == 0.f)
                            Log(Debug::Info)
                                << std::dec << "[a11y] autowalk channel cost=" << waterCost << " points=" << path.size()
                                << " check=" << (followed ? "onward" : "channel")
                                << " approach=" << candidate.mApproach.size() << " swim=" << candidate.mWater;
                    }
                    if (recheck || (best && (plan.mResume || best->mWater < Constants::CellSizeInUnits * 0.5f)))
                        break;
                }
                if (recheck)
                    Log(Debug::Info) << "[a11y] autowalk rechecked original channel points="
                                     << offered->mWaterGuide.size() << " connected=" << static_cast<bool>(best);
                if (!best)
                    return false;
                plan = std::move(*best);
                return true;
            }

            bool followChannel(CrossingPlan& plan, const osg::Vec3f& from, std::deque<osg::Vec3f> path, float margin)
            {
                const auto wet = channel(margin);
                auto last = from;
                bool entered = mLand.mDeepWater(last);
                unsigned detours = 0;
                auto origin = from;
                int index = 0;
                while (!path.empty())
                {
                    // Use the same evenly spaced samples as WalkSurface::connects
                    // when following the segments it approved for a detour.
                    const auto delta = path.front() - origin;
                    const int count = WalkSurface::segmentSteps(delta);
                    const auto sample = origin + delta * (static_cast<float>(++index) / count);
                    const auto step = wet.step(last, sample, true);
                    if (!step)
                    {
                        if (++detours > 3)
                            return false;
                        // Rejoin a later part of the same route around low
                        // bridges or protrusions. Never jump a missing link.
                        auto join = path.begin();
                        std::deque<osg::Vec3f> around;
                        unsigned probes = 0;
                        // Near a land target the last mesh point may be
                        // behind a steep bank. Look for supported footing in
                        // reach or a dry exit with a checked onward walk.
                        if (entered && mDepth <= 0.f && horizontal(mEnd - last) < 700.f)
                        {
                            around = wet.detour(
                                last, mEnd,
                                [&](const osg::Vec3f& p) {
                                    if (mLand.mDeepWater(p) || !mLand.step(p, p, true))
                                        return false;
                                    const auto level = waterInScene(p);
                                    return connects(p) || ((!level || p.z() >= *level) && onward(p));
                                },
                                plan.mDrop > 0.f ? &mDescentDetourBudget : nullptr);
                            if (!around.empty())
                                join = path.end();
                        }
                        for (; join != path.end() && probes < 3; ++join)
                        {
                            const float distance = (*join - last).length();
                            if (distance < mRadius * 3 || !wet.step(*join, *join, true))
                                continue;
                            ++probes;
                            auto bypass = wet;
                            if (margin > 0 && mLand.mDeepWater(*join))
                            {
                                // A shortcut over an island would turn this
                                // detour into two separate crossings. Prefer
                                // staying in the same channel up to the join.
                                bypass.mDeepWater = [&](const osg::Vec3f& p) {
                                    const auto level = waterInScene(p);
                                    return !level || p.z() >= *level || wet.mDeepWater(p);
                                };
                            }
                            around = bypass.detour(
                                last, *join,
                                [&](const osg::Vec3f& p) {
                                    return (p - *join).length() < 60.f && bypass.connects(p, *join);
                                },
                                plan.mDrop > 0.f ? &mDescentDetourBudget : nullptr);
                            if (!around.empty())
                                break;
                        }
                        if (around.empty())
                            return false;
                        // Preserve the turn where the detour actually starts.
                        if (index > 1)
                            (entered ? plan.mPath : plan.mApproach).push_back(last);
                        origin = last;
                        index = 0;
                        path.erase(path.begin(), join);
                        path.insert(path.begin(), around.begin(), around.end());
                        continue;
                    }
                    if (terrainAt(mLand, *step).mContact != HazardContact::None)
                        return false;
                    const bool deep = mLand.mDeepWater(*step);
                    if (deep && !entered)
                    {
                        entered = true;
                        plan.mApproach.push_back(last);
                    }
                    if (entered)
                    {
                        plan.mWater += horizontal(*step - last);
                        const auto level = waterInScene(*step);
                        // A submerged sandbar is still part of the same body
                        // of water. Hand off only on reaching the bank, where
                        // both swimmers and water walkers can stand on land.
                        if (!deep && (!level || step->z() >= *level))
                        {
                            plan.mPath.push_back(*step);
                            return true;
                        }
                    }
                    if (index == count)
                    {
                        origin = *step;
                        index = 0;
                        (entered ? plan.mPath : plan.mApproach).push_back(*step);
                        path.pop_front();
                    }
                    last = *step;
                }
                if (!entered || !connects(last))
                    return false;
                if (mDepth <= 0.f)
                    return !mLand.mDeepWater(last);

                const auto end = diveTo(last);
                if (!end)
                    return false;
                plan.mDepth = mDepth;
                plan.mPath.push_back(*end);
                return true;
            }

            bool onward(const osg::Vec3f& landing) const
            {
                if (mDepth > 0.f)
                    return false;
                if (mReachable(landing)
                    || ((landing - mEnd).length() < 700.f && mLand.connects(landing, mEnd) && mReachable(mEnd)))
                    return true;
                const auto path = route(landing, mEnd, DetourNavigator::Flag_walk);
                if (path.empty() || !mReachable(path.back()))
                    return false;
                auto from = landing;
                for (const auto& wp : path)
                {
                    const auto floor = mLand.follow(from, wp);
                    if (!floor)
                        return false;
                    from = *floor;
                }
                return mReachable(from);
            }

            // Follow one descending face to a body-width of stable footing
            // or to open water. A second ledge needs its own plan.
            bool descend(CrossingPlan& plan, const osg::Vec3f& edge, const osg::Vec3f& lip, const osg::Vec3f& dir) const
            {
                // Keep the approach on the measured centre line, but
                // assess the full fall from the support under the body.
                plan.mTakeoffRise
                    = plan.mSill > 0.f || plan.mEffects.mLevitate.active() ? 0.f : takeoffRise(mLand, edge);
                auto crest = lip;
                crest.z() = std::max(lip.z(), edge.z() + plan.mTakeoffRise);
                const osg::Vec3f up(0, 0, mLand.mHalf.z());
                if (plan.mTakeoffRise > 0.f)
                {
                    const osg::Vec3f head(0, 0, 2 * up.z() - mRadius);
                    const osg::Vec3f lift(0, 0, plan.mTakeoffRise);
                    if (mLand.mPhysics.castSphere(edge + head, edge + head + lift, mRadius, solid).mHit
                        || mLand.mPhysics.castSphere(edge + head + lift, crest + head, mRadius, solid).mHit)
                        return false;
                }
                auto last = lip;
                float flat = 0.f;
                bool steep = false;
                float footing = 0.f;
                std::optional<osg::Vec3f> landing;
                const auto wet = channel();
                for (float distance = 16.f; distance <= 3072.f; distance += 16.f)
                {
                    auto point = lip + dir * distance;
                    point.z() = last.z();
                    const auto floor = mLand.mPhysics.castRay(
                        point + osg::Vec3f(0, 0, Constants::sStepSizeUp), point - osg::Vec3f(0, 0, 4096), ground);
                    const auto waterFloor = wet.mWaterFloor(point);
                    const bool deep = waterFloor && (!floor.mHit || floor.mHitPos.z() < *waterFloor);
                    if (!floor.mHit && !deep)
                        return false;
                    const float z = deep ? *waterFloor : floor.mHitPos.z();
                    // Only a checked ledge permits a discontinuity at takeoff.
                    const bool drop = last.z() - z > MWPhysics::sStepSizeDown;
                    if (z > last.z() + 8.f || drop != (distance == 16.f && !plan.mSlopeStart))
                        return false;
                    point.z() = z;
                    // At takeoff the body still overlaps the top of the
                    // ledge. Sweep the landing column once clear of it.
                    const float lift = std::clamp((last.z() - z) * mRadius / 16.f, 0.f, 3 * mRadius);
                    const osg::Vec3f support(0, 0, lift);
                    if ((plan.mSlopeStart || distance > 3 * mRadius)
                        && (mLand.mPhysics.castSphere(last + up + support, point + up + support, mRadius, solid).mHit
                            || mLand.mPhysics
                                   .castSphere(last + up * 2 + support, point + up * 2 + support, mRadius, solid)
                                   .mHit))
                        return false;
                    if (!plan.mSlopeStart && distance > 2 * mRadius && distance <= 3 * mRadius
                        && mLand.mPhysics
                               .castSphere(
                                   { point.x(), point.y(), lip.z() + up.z() }, point + up + support, mRadius, solid)
                               .mHit)
                        return false;
                    if (terrainAt(mLand, point).mContact != HazardContact::None)
                        return false;
                    if (deep)
                    {
                        const auto level = waterInScene(point);
                        if (!level || *level > lip.z() || wet.mDeepWater(point))
                            return false;
                        if (plan.mSlopeStart && (!steep || lip.z() - *level <= MWPhysics::sStepSizeDown))
                            return false;
                        plan.mDrop = crest.z() - *level;
                        plan.mSlope = distance > mRadius * 2;
                        if (plan.mSlope)
                            plan.mSlopeLanding = landing;
                        // Get the whole actor clear of the bank before turning.
                        const auto entry = point + dir * (2 * mRadius);
                        if (!wet.connects(point, entry) || !mLand.mDeepWater(entry))
                            return false;
                        if (!plan.mSlope && !clearWaterLanding(mLand, crest, entry))
                        {
                            if (mStats)
                                ++mStats->mBlockedDrops;
                            return false;
                        }
                        plan.mPath.push_back(entry);
                        return true;
                    }
                    const bool stable = floor.mHitNormal.z() >= std::cos(osg::DegreesToRadians(Constants::sMaxSlope));
                    steep = steep || !stable;
                    // Aim inside a continuous walkable stretch, leaving room
                    // for the whole body and residual horizontal motion.
                    if (!plan.mSlopeStart && !landing && distance > 3 * mRadius)
                    {
                        footing = stable && z <= last.z() && last.z() - z <= 16.f ? footing + 16.f : 0.f;
                        if (footing >= 6 * mRadius)
                        {
                            const auto center = point - dir * (3 * mRadius);
                            const auto hit = mLand.mPhysics.castRay(center + up * 2, center - up, ground);
                            const osg::Vec3f side(dir.y(), -dir.x(), 0.f);
                            if (hit.mHit && hit.mHitNormal.z() >= std::cos(osg::DegreesToRadians(Constants::sMaxSlope))
                                && mLand.step(hit.mHitPos, hit.mHitPos + side * mRadius, true)
                                && mLand.step(hit.mHitPos, hit.mHitPos - side * mRadius, true))
                                landing = hit.mHitPos;
                        }
                    }
                    flat = stable && std::abs(z - last.z()) < 4.f ? flat + 16.f : 0.f;
                    if (flat >= mRadius * 2 && !mLand.mDeepWater(point))
                    {
                        if (plan.mSlopeStart || !mLand.step(point, point + dir * mRadius, true)
                            || !mLand.canLandFrom(crest, point))
                            return false;
                        plan.mDrop = crest.z() - z;
                        plan.mPath.push_back(point);
                        return true;
                    }
                    last = point;
                }
                return false;
            }

            bool flight(CrossingPlan& plan) const
            {
                if (!plan.mEffects.mLevitate.active())
                    return true;
                // Keep the feet above the waterline until an intentional
                // dive. Clear the rim before descending, not through it.
                const auto lift = [&](osg::Vec3f& p) {
                    if (const auto level = waterInScene(p))
                        p.z() = std::max(p.z(), *level + 8.f);
                };
                for (auto& p : plan.mApproach)
                    lift(p);
                for (auto& p : plan.mPath)
                    if (&p != &plan.mPath.back() || plan.mDepth <= 0.f)
                        lift(p);
                if (plan.mDrop <= 0.f)
                    return true;
                auto above = plan.mApproach.empty() ? plan.mStart : plan.mApproach.back();
                above.z() += plan.mSill + 2 * mRadius;
                auto over = plan.mPath.front();
                over.z() = above.z();
                const osg::Vec3f up(0, 0, mLand.mHalf.z());
                if (mLand.mPhysics.castSphere(above + up, over + up, mRadius, solid).mHit
                    || mLand.mPhysics.castSphere(over + up, plan.mPath.front() + up, mRadius, solid).mHit)
                    return false;
                plan.mPath.push_front(over);
                plan.mPath.push_front(above);
                return true;
            }

            bool gap(CrossingPlan& plan, const osg::Vec3f& dir) const
            {
                if (mDepth > 0.f || std::abs(plan.mStart.z() - mEnd.z()) > mLand.mHalf.z())
                    return false;
                const auto limit = std::min(550.f, horizontal(mEnd - plan.mStart));
                auto lip = plan.mStart;
                for (float d = 8.f; d < limit; d += 8.f)
                {
                    const auto next = mLand.step(lip, plan.mStart + dir * d, true);
                    if (next)
                    {
                        lip = *next;
                        continue;
                    }
                    const auto start = lip - dir * (mRadius + 10.f);
                    if (d < mRadius + 10.f || !mLand.connects(plan.mStart, start))
                        return false;
                    const auto landing = playerGap(mPlayer, mLand, start, dir);
                    if (!landing || !onward(landing->mRunout))
                        return false;
                    plan.mGap = landing->mWidth;
                    plan.mApproach.push_back(start);
                    plan.mPath.push_back(landing->mRunout);
                    return true;
                }
                return false;
            }

            // Try a straight crossing only as far as the first safe stopping
            // place. The graph already considers paths around this field.
            std::unique_ptr<CrossingPlan> crossField(const osg::Vec3f& from, const osg::Vec3f& first,
                const osg::Vec3f& direction, float damage, JourneyStats& stats, unsigned& samples) const
            {
                std::deque<osg::Vec3f> path{ first };
                float clear = 0.f;
                while (clear < 2 * mRadius + 16.f)
                {
                    if (++samples > 2048)
                    {
                        stats.mLimited = true;
                        return {};
                    }
                    const auto& last = path.back();
                    const auto step = mLand.step(last, last + direction * 16.f, true);
                    if (!step)
                        return {};
                    clear = onHazard(mLand, *step) ? 0.f : clear + 16.f;
                    path.push_back(*step);
                }
                auto plan = std::make_unique<CrossingPlan>();
                if (terrainFrom(mPlayer, mLand, from, path, *plan, false) != TerrainRoute::Offer
                    || plan->mDamage + damage >= mPlayer.getClass().getCreatureStats(mPlayer).getHealth().getCurrent())
                {
                    ++stats.mRejected;
                    return {};
                }
                return plan;
            }

            // The body can meet a low wall before the foot probe reaches
            // the drop. Find its far lip, still at the takeoff floor's height.
            // Only takeoff() and descend() together can authorize this edge.
            std::optional<osg::Vec3f> raisedLip(const osg::Vec3f& from, const osg::Vec3f& dir) const
            {
                const osg::Vec3f up(0, 0, mLand.mHalf.z() * 2);
                const osg::Vec3f down(0, 0, MWPhysics::sStepSizeDown);
                bool raised = false;
                for (float distance = 8.f; distance <= 6 * mRadius; distance += 8.f)
                {
                    if (!raised && distance > 2 * mRadius + 16.f)
                        break;
                    const auto p = from + dir * distance;
                    const auto hit = mLand.mPhysics.castRay(p + up, p - down, solid);
                    if (!hit.mHit)
                    {
                        if (raised)
                            return p - dir * 8.f;
                        break;
                    }
                    const float height = hit.mHitPos.z() - from.z();
                    if (height > Constants::sStepSizeUp)
                        raised = true;
                    else if (raised)
                        break;
                }
                return {};
            }

            // A standing jump can clear a low sill at the edge if the last
            // rise fits the engine step and there is room for the whole body.
            // Sample the top across the actor's width to avoid crenellations.
            bool takeoff(CrossingPlan& plan, osg::Vec3f& edge, const osg::Vec3f& lip, const osg::Vec3f& dir) const
            {
                const osg::Vec3f up(0, 0, mLand.mHalf.z());
                const auto beyond = lip + dir * (2 * mRadius);
                if (const auto floor = takeoffFooting(mLand, edge, lip);
                    floor && !mLand.mPhysics.castSphere(*floor + up, beyond + up, mRadius, solid).mHit)
                {
                    edge = *floor;
                    return true;
                }

                const float jump = mPlayer.getClass().getJump(mPlayer);
                const float apex = jump * jump / (2 * Constants::GravityUnits);
                if (apex <= 0.f || apex > 240.f)
                    return false;
                const float maxRise = sillReach(jump);
                const osg::Vec3f side(dir.y(), -dir.x(), 0);
                const osg::Vec3f lift(0, 0, maxRise + mRadius);
                const auto back = lip - dir * (5 * mRadius);
                if (mLand.mPhysics.castSphere(back + lift, beyond + lift, mRadius, solid).mHit)
                    return false;
                float rise = 0.f;
                float width = 0.f;
                for (float d = 0.f; d < 4 * mRadius; d += 8.f)
                {
                    for (float offset : { -mRadius, 0.f, mRadius })
                    {
                        const auto p = lip - dir * d + side * offset;
                        const auto top = mLand.mPhysics.castRay(p + lift + up * 2, p - up, solid);
                        if (!top.mHit || top.mHitPos.z() < p.z() - Constants::sStepSizeUp)
                            return false;
                        const float height = top.mHitPos.z() - p.z();
                        if (height > maxRise)
                            return false;
                        if (height > Constants::sStepSizeUp)
                        {
                            width = d;
                            rise = std::max(rise, height);
                        }
                    }
                }
                if (rise == 0.f)
                    return false;
                edge = lip - dir * (width + mRadius + sillSetback);
                const osg::Vec3f head(0, 0, 2 * up.z() - mRadius);
                if (!mLand.step(edge, edge, true)
                    || mLand.mPhysics.castSphere(edge + head, edge + head + lift, mRadius, solid).mHit
                    || mLand.mPhysics.castSphere(edge + head + lift, beyond + head + lift, mRadius, solid).mHit)
                    return false;
                plan.mSill = rise;
                return true;
            }

            // A clear centre line can run past a post that deflects the
            // player's shoulder. A sweep alone also hits harmless trim.
            // For a short direct run to a ledge, skip the takeoff only
            // when walking into the obstruction actually misses the turn.
            bool missesEdge(const osg::Vec3f& start, const osg::Vec3f& edge) const
            {
                auto direction = edge - start;
                direction.z() = 0.f;
                const float distance = direction.normalize();
                constexpr float tolerance = CrossingPlan::sApproachTolerance;
                if (distance < tolerance || distance > 10 * mRadius)
                    return false;
                const osg::Vec3f step(0, 0, Constants::sStepSizeUp + 1.f);
                if (mLand.mPhysics.isActorPathClear(mPlayer, start + step, edge + step))
                    return false;

                bool blocked = false;
                const auto stop = [&](std::span<const MWPhysics::WalkSample> path) {
                    const auto& feet = path.back().mFeet;
                    if (horizontal(feet - edge) < tolerance)
                        return true;
                    blocked = (feet - edge) * direction > tolerance
                        || (path.size() >= 4 && (feet - path[path.size() - 4].mFeet).length2() < 0.01f);
                    return blocked;
                };
                // Slow walkers can exhaust the sample buffer. Inconclusive
                // previews leave the normal approach and landing checks intact.
                std::array<MWPhysics::WalkSample, 96> samples;
                const float speed = groundSpeed(mPlayer) * std::min(distance / (2 * mRadius), 1.f);
                return mLand.mPhysics.previewWalk(mPlayer, start, direction * speed, { samples, 0.f, {}, stop })
                    && blocked;
            }

            // Find a reachable edge by probing parallel lines across the
            // intended bearing. A railing is a wall, never a launch command.
            bool ledge(
                CrossingPlan& plan, const osg::Vec3f& origin, const osg::Vec3f& dir, int halfWidth, JourneyStats& stats)
            {
                const osg::Vec3f side(dir.y(), -dir.x(), 0);
                const auto start = plan.mStart;
                for (int i = 0; i <= 2 * halfWidth; ++i)
                {
                    const int index = i % 2 ? (i + 1) / 2 : -i / 2;
                    const auto centre = origin + side * (index * 16.f);
                    std::optional<osg::Vec3f> prev;
                    for (float along = -256.f; along <= 384.f; along += 16.f)
                    {
                        const auto p = centre + dir * along;
                        const auto surface = mLand.step(p, p, false);
                        if (surface)
                        {
                            prev = surface;
                            continue;
                        }
                        if (!prev)
                            continue;
                        const auto lip = *prev;
                        prev.reset();
                        auto edge = lip - dir * (mRadius * 1.5f);
                        CrossingPlan candidate = plan;
                        if (!takeoff(candidate, edge, lip, dir))
                            continue;
                        ++stats.mTakeoffs;
                        if (!descend(candidate, edge, lip, dir))
                            continue;
                        ++stats.mLandings;
                        const auto landing = candidate.mPath.front();
                        const bool wet = mLand.mDeepWater(landing);
                        if (wet)
                            ++stats.mWaterLandings;
                        const bool connected = wet ? water(candidate, landing) : onward(landing);
                        if (!connected && !canAddDeparture(mDepartures, landing, wet, mRadius))
                            continue;
                        candidate.mLip = lip;
                        candidate.mDirection = dir;
                        if (!mLand.connects(start, edge))
                        {
                            candidate.mApproach = route(start, edge, DetourNavigator::Flag_walk);
                            if (candidate.mApproach.empty() || (candidate.mApproach.back() - edge).length() > 150.f)
                            {
                                ++stats.mMissedApproaches;
                                continue;
                            }
                            auto from = start;
                            bool valid = true;
                            for (auto& wp : candidate.mApproach)
                            {
                                const auto floor = mLand.follow(from, wp);
                                if (!floor)
                                {
                                    valid = false;
                                    break;
                                }
                                wp = from = *floor;
                            }
                            if (!valid || !mLand.connects(from, edge))
                            {
                                ++stats.mMissedApproaches;
                                continue;
                            }
                        }
                        else if (!wet && candidate.mSill == 0.f && !candidate.mEffects.mLevitate.active()
                            && missesEdge(start, edge))
                        {
                            ++stats.mMissedApproaches;
                            ++stats.mDeflectedApproaches;
                            continue;
                        }
                        candidate.mApproach.push_back(edge);
                        CrossingPlan approach;
                        if (checkTerrain(mPlayer, candidate.mApproach, approach) != TerrainRoute::Clear)
                            continue;
                        if (!connected)
                        {
                            // Only the approach and descent have been checked.
                            // The shared search must still connect to the target.
                            if (wet)
                                candidate.mWater = 2 * mRadius;
                            mDepartures.push_back(std::move(candidate));
                            continue;
                        }
                        plan = std::move(candidate);
                        return true;
                    }
                }
                return false;
            }

            // A new walk can start partway down the bank, with no lip or
            // jump. Probe downhill from the feet, then validate the entire
            // swim and exit just as for a descent from above.
            bool slope(CrossingPlan& plan)
            {
                const osg::Vec3f up(0, 0, mLand.mHalf.z());
                const auto floor = mLand.mPhysics.castRay(plan.mStart + up, plan.mStart - up, ground);
                if (!floor.mHit || std::abs(floor.mHitPos.z() - plan.mStart.z()) > Constants::sStepSizeUp
                    || mLand.mDeepWater(plan.mStart) || terrainAt(mLand, plan.mStart).mContact != HazardContact::None)
                    return false;
                osg::Vec3f downhill(floor.mHitNormal.x(), floor.mHitNormal.y(), 0.f);
                if (downhill.normalize() == 0.f)
                    return false;
                const float heading = std::atan2(downhill.y(), downhill.x());
                for (int offset : { 0, 1, -1, 2, -2, 3, -3 })
                {
                    const float angle = heading + offset * std::numbers::pi_v<float> / 8.f;
                    auto candidate = plan;
                    candidate.mSlopeStart = true;
                    candidate.mLip = plan.mStart;
                    candidate.mDirection.set(std::cos(angle), std::sin(angle), 0.f);
                    if (!descend(candidate, candidate.mLip, candidate.mLip, candidate.mDirection))
                        continue;
                    const auto entry = candidate.mPath.front();
                    if (water(candidate, entry))
                    {
                        plan = std::move(candidate);
                        return true;
                    }
                    // A fresh start partway down a slope has no separate
                    // lip to rediscover. Preserve its checked water entry
                    // even when a mesh corridor to the bank is missing.
                    if (canAddDeparture(mDepartures, entry, true, mRadius))
                    {
                        candidate.mWater = 2 * mRadius;
                        mDepartures.push_back(std::move(candidate));
                    }
                }
                return false;
            }

            // Prefer a drop toward the destination. If that face is blocked,
            // inspect nearby faces of the upper level, including the end of
            // the walkable route. A partial path only suggests where to look.
            bool findDescent(CrossingPlan& plan, const osg::Vec3f& dir, JourneyStats& stats)
            {
                // Probe the same launch sites when offering and confirming.
                // A climb can start with a descent into water. Introducing a
                // new downhill shortcut during confirmation can displace an
                // unchanged, verified route in the mixed search.
                if (plan.mStart.z() - mEnd.z() < MWPhysics::sStepSizeDown)
                    return false;
                const float octant = std::numbers::pi_v<float> / 4.f;
                const float heading = std::atan2(dir.y(), dir.x());
                const float aligned = std::round(heading / octant) * octant;
                const auto bearing = [&](int offset) {
                    const float angle = aligned + offset * octant;
                    return osg::Vec3f(std::cos(angle), std::sin(angle), 0);
                };
                if (slope(plan) || ledge(plan, plan.mStart, dir, 80, stats)
                    || (std::abs(heading - aligned) > 0.0001f && ledge(plan, plan.mStart, bearing(0), 80, stats)))
                    return true;

                // Use a smaller neighbourhood for alternate bearings. At the
                // starting point we have already checked the forward direction.
                const auto around = [&](const osg::Vec3f& centre, bool forward) {
                    for (int offset : { 0, 1, -1, 2, -2, 3, -3, 4 })
                        if ((forward || offset != 0) && ledge(plan, centre, bearing(offset), 24, stats))
                            return true;
                    return false;
                };
                plan.mIndirect = true;
                const auto highGround = [&](const osg::Vec3f& p) {
                    return horizontal(p - plan.mStart) > 2 * mRadius && p.z() - mEnd.z() > MWPhysics::sStepSizeDown;
                };
                const auto upper = route(plan.mStart, mEnd, DetourNavigator::Flag_walk);
                if (!upper.empty() && highGround(upper.back()) && around(upper.back(), true))
                    return true;

                // If the destination tile is absent there may be no mesh
                // corridor at all. The preceding dry search can still have
                // reached an edge well away from the player. Probe around
                // that point too. It grants no permission to skip the walk
                // to the actual lip or any landing and clearance checks.
                if (stats.mExpanded && !stats.mNearestSwimming && highGround(stats.mNearest)
                    && (upper.empty() || (upper.back() - stats.mNearest).length() > 1.f))
                {
                    stats.mProbedWalkEnd = true;
                    if (around(stats.mNearest, true))
                        return true;
                }
                return around(plan.mStart, false);
            }
        };
        // An edge of the walk mesh can stop before the physical edge
        // or a slope can carry the character beyond the next polygon.
        // Follow a steady heading to a stable landing. For water require
        // a single uninterrupted drop. The dry solver does not predict
        // swimming, so terminate the forecast at the first immersion.
        std::optional<WalkLanding> forecastLanding(const Planner& planner, const osg::Vec3f& start,
            const osg::Vec3f& aim, const WalkReach& hazard, float slowFallSeconds, bool water, bool rim = false,
            MWPhysics::WalkJump jump = {})
        {
            const auto& player = planner.mPlayer;
            const auto& surface = planner.mLand;
            const auto& cls = player.getClass();
            const auto& stats = cls.getCreatureStats(player);
            if (stats.getStance(MWMechanics::CreatureStats::Stance_Sneak) || hazard(start))
                return {};
            const float speed = groundSpeed(player);
            const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
            const float stride = speed * MWBase::Environment::get().getWorld()->getPhysicsFrameRateDt();
            auto direction = aim - start;
            direction.z() = 0.f;
            const float distance = direction.normalize();
            if (!(stride > 0.f && stride < radius / 2 && distance > radius))
                return {};
            std::array<MWPhysics::WalkSample, 180> samples;
            const float fall = std::sqrt(2.f * std::max(0.f, start.z() - aim.z()) / Constants::GravityUnits);
            const float reach = std::max(distance, speed * fall) + 7 * radius;
            auto steps = std::span(samples).first(
                rim ? samples.size() : static_cast<std::size_t>(std::min(120.f, reach / stride + 6)));
            float high = start.z();
            float low = high;
            unsigned supported = 0;
            std::optional<WalkLanding> best;
            float closest = 6 * radius;
            bool falling = false;
            float lastSupport = high;
            const auto stop = [&](std::span<const MWPhysics::WalkSample> path) {
                const auto& sample = path.back();
                const auto& p = sample.mFeet;
                if (hazard(p) || (p.z() - low > Constants::sStepSizeUp && (jump.mSpeed <= 0.f || falling)))
                    return true;
                if (rim && start.z() - p.z() > MWPhysics::sStepSizeDown)
                    falling = true;
                high = std::max(high, p.z());
                low = std::min(low, p.z());
                if (water)
                {
                    // A bank can slope down before the rear foot leaves
                    // the rim. Measure from the last walkable step. Reject
                    // any ground contact after leaving it, including a
                    // steep face partway down to the water.
                    if ((sample.mSteep && lastSupport - p.z() > Constants::sStepSizeUp)
                        || (falling && (sample.mSteep || sample.mGrounded)))
                        return true;
                    if (sample.mGrounded && !sample.mSteep)
                        lastSupport = p.z();
                    falling |= !sample.mGrounded;
                    if (!surface.mDeepWater(p))
                        return false;
                    const auto channel = planner.channel();
                    const auto level = planner.waterInScene(p);
                    const auto depth = channel.mWaterFloor(p);
                    if (!falling || !level || !depth || high - *level <= MWPhysics::sStepSizeDown)
                        return true;
                    const osg::Vec3f entry(p.x(), p.y(), *depth);
                    if (channel.mDeepWater(entry) || hazard(entry)
                        || !clearWaterLanding(surface, { start.x(), start.y(), high }, entry))
                        return true;
                    best = WalkLanding{ entry, high - *level };
                    return true;
                }
                if (surface.mDeepWater(p))
                    return true;
                supported = sample.mGrounded && !sample.mSteep ? supported + 1 : 0;
                if (supported < 6 || high - low <= MWPhysics::sStepSizeDown)
                    return false;
                const auto& feet = path[path.size() - 5].mFeet;
                if (rim)
                {
                    if (!falling)
                        return false;
                    auto across = feet - start;
                    across.z() = 0.f;
                    const float along = across * direction;
                    // Do not plan to slide around an obstruction, or
                    // carry on over a second edge after touching down.
                    if (along < 2 * radius || (across - direction * along).length() > 2 * radius)
                        return true;
                    const auto floor = surface.step(feet, feet, true);
                    if (!floor || std::abs(feet.z() - floor->z()) > Constants::sStepSizeUp)
                        return true;
                    best = WalkLanding{ feet, high - low };
                    return true;
                }
                const float error = (feet - aim).length();
                if (error >= closest || (feet - aim) * direction < -radius || std::abs(feet.z() - aim.z()) > 3 * radius)
                    return false;
                const auto floor = surface.step(feet, feet, true);
                if (!floor || std::abs(feet.z() - floor->z()) > Constants::sStepSizeUp)
                    return false;
                best = WalkLanding{ feet, high - low };
                closest = error;
                return false;
            };
            if (!surface.mPhysics.previewWalk(player, start, direction * speed, { steps, slowFallSeconds, jump, stop }))
                return {};
            return best;
        }

        // A ray can miss railings that collide only with actors. Sweep
        // the actual body at stepping height and then above the sill.
        // Require headroom and measure how high the player must jump.
        std::optional<float> rimHeight(const Planner& planner, const osg::Vec3f& from, const osg::Vec3f& direction)
        {
            const auto& physics = planner.mLand.mPhysics;
            const auto& player = planner.mPlayer;
            const auto beyond = direction * (3 * planner.mRadius);
            const auto clear = [&](float height) {
                const auto up = from + osg::Vec3f(0, 0, height);
                return physics.isActorPathClear(player, up, up + beyond);
            };
            float low = Constants::sStepSizeUp;
            if (clear(low))
                return 0.f;
            const float speed = player.getClass().getJump(player);
            float high = sillReach(speed);
            if (speed <= 0.f || high <= low || high > 240.f || !clear(high)
                || !physics.isActorPathClear(player, from, from + osg::Vec3f(0, 0, high)))
                return {};
            for (int i = 0; i < 7; ++i)
            {
                const float mid = (low + high) / 2;
                (clear(mid) ? high : low) = mid;
            }
            return high;
        }

        std::optional<WalkLanding> rimLanding(const Planner& planner, const osg::Vec3f& from,
            const osg::Vec3f& direction, const WalkReach& hazard, const CrossingEffect& slow,
            WalkMeshStats* stats = nullptr)
        {
            const auto& player = planner.mPlayer;
            const auto sill = rimHeight(planner, from, direction);
            // The search can reject hundreds of alternatives. Only
            // report this detail at the actual, approved takeoff.
            const auto failed = [&](const char* reason, float side = 0.f, float drift = -1.f,
                                    float extraDrop = 0.f) -> std::optional<WalkLanding> {
                if (!stats)
                    Log(Debug::Info) << "[a11y] autowalk rim check failed reason=" << reason
                                     << " sill=" << sill.value_or(-1.f) << " side=" << side << " drift=" << drift
                                     << " extraDrop=" << extraDrop;
                return {};
            };
            if (!sill)
                return failed("clearance");
            const auto aim = from + direction * (4 * planner.mRadius);
            MWPhysics::WalkJump jump;
            if (*sill > 0.f)
            {
                jump.mSpeed = player.getClass().getJump(player);
                const auto dt = MWBase::Environment::get().getWorld()->getPhysicsFrameRateDt();
                if (*sill > rimJumpReach(jump.mSpeed, dt))
                {
                    if (stats)
                        ++stats->mTightSills;
                    return failed("jump");
                }
                if (stats)
                    ++stats->mSills;
                auto takeoff
                    = measureSillJump(planner.mLand, from, direction, *sill, jump.mSpeed, jumpAirSpeed(player), dt);
                jump.mAdvanceHeight = takeoff.updateAdvanceHeight(dt);
            }
            if (stats)
                ++stats->mRimProbes;
            const auto preview = [&](const osg::Vec3f& offset) {
                return forecastLanding(planner, from + offset, aim + offset, hazard, slow.mSeconds, false, true, jump);
            };
            auto result = preview({});
            if (!result)
                return failed("centre");
            // Check the corners of the permitted launch interval. A small
            // shift near a thin wall can put the feet on a different roof.
            const osg::Vec3f side(direction.y(), -direction.x(), 0.f);
            const float drop = result->mDrop + Constants::sStepSizeUp;
            for (float sign : { -1.f, 1.f })
            {
                const float offset = sign * CrossingPlan::sEdgeTolerance;
                const auto other = preview(side * offset);
                if (!other)
                    return failed("side", offset);
                const float drift = (other->mFeet - result->mFeet).length();
                if (drift > planner.mRadius || other->mDrop > drop)
                    return failed("unstable", offset, drift, other->mDrop - result->mDrop);
            }
            // The forecast already includes the jump. Keep the two
            // heights separate for the announcement and damage check.
            result->mRim = true;
            result->mSill = *sill;
            result->mDrop -= *sill;
            return result;
        }

        // A corner grazing the edge can change the runout by a full
        // body width. Check damaging falls at both extremes of the
        // driver's alignment tolerance, then again at actual takeoff.
        std::optional<WalkLanding> dryLanding(const Planner& planner, const osg::Vec3f& from, osg::Vec3f& aim,
            const WalkReach& hazard, const CrossingEffect& slow, unsigned& unstable)
        {
            const auto checked = [&](const osg::Vec3f& toward) -> std::optional<WalkLanding> {
                const float support = takeoffRise(planner.mLand, from);
                const auto start = from + osg::Vec3f(0, 0, support);
                auto landing = forecastLanding(planner, start, toward, hazard, slow.mSeconds, false);
                if (!landing)
                    return {};
                const float rise = std::max(Constants::sStepSizeUp, support);
                landing->mDrop = std::max(landing->mDrop, from.z() + rise - landing->mFeet.z());
                // A timed spell may have expired by a later ledge.
                if (!slow.active() || std::isfinite(slow.mSeconds))
                    landing->mDamage = predictFallDamage(planner.mPlayer, landing->mDrop);
                if (landing->mDamage <= 0.f)
                    return landing;
                const auto dir = toward - from;
                osg::Vec3f side(-dir.y(), dir.x(), 0.f);
                side.normalize();
                side *= CrossingPlan::sEdgeTolerance;
                for (const auto& offset : { side, -side })
                {
                    const auto check
                        = forecastLanding(planner, start + offset, toward + offset, hazard, slow.mSeconds, false);
                    if (!check || (check->mFeet - landing->mFeet).length() > planner.mRadius
                        || check->mDrop > landing->mDrop)
                    {
                        ++unstable;
                        return {};
                    }
                }
                return landing;
            };
            const auto before = unstable;
            auto landing = checked(aim);
            if (landing || unstable == before || unstable > 4)
                return landing;
            // Keep the takeoff and try aiming a little to either side
            // of the same landing area. Check the actual onward walk
            // from wherever the adjusted heading puts the player.
            const auto dir = aim - from;
            osg::Vec3f side(-dir.y(), dir.x(), 0.f);
            side.normalize();
            side *= planner.mRadius;
            for (const auto& offset : { side, -side })
            {
                if (auto alternative = checked(aim + offset))
                {
                    aim += offset;
                    return alternative;
                }
            }
            return {};
        }
    }

    float CrossingPlan::edgeTolerance(float stalled) const
    {
        // On a raised, sloping rim even a fraction of the allowed offset
        // can put a foot on a different face. Aim closer to the centre.
        // If movement rounds to zero, let the usual forecasts at the
        // actual position and on both sides decide whether to proceed.
        if (mRim && mSill == 0.f && mTakeoffRise > 0.f && stalled < 0.5f)
            return 0.3f;
        return sEdgeTolerance;
    }

    bool CrossingPlan::sameSill(float height, const osg::Vec3f& offset) const
    {
        if (std::abs(height - mSill) <= 2.f)
            return true;
        // A corner can raise the feet without changing the top of
        // the wall. Only accept a lower jump at that same crest, from
        // inside the range tested on both sides of the launch.
        return mRim && height > 0.f && height < mSill && horizontal(offset) <= sEdgeTolerance
            && offset.z() <= Constants::sStepSizeUp && std::abs(height + offset.z() - mSill) <= 2.f;
    }

    WalkBlockage::Type checkCrossingStart(const MWWorld::Ptr& player, CrossingPlan& plan)
    {
        using Reason = WalkBlockage::Type;
        if (plan.mPath.empty())
            return Reason::Changed;
        auto& world = *MWBase::Environment::get().getWorld();
        const auto surface = walkSurface(world, player);
        // The last bank or dry landing must still be free of unapproved
        // hazards. A gap also gets a fresh jump check at takeoff.
        if (plan.mTerrain.empty() && plan.mDepth <= 0.f && onHazard(surface, plan.mPath.back()))
            return Reason::UnsafeTerrain;
        if (plan.mGap > 0.f)
            return Reason::None;
        const auto pos = player.getRefData().getPosition().asVec3();
        if (!plan.mTerrain.empty())
        {
            auto groundPath = surface;
            bool found = false;
            groundPath.mDeepWater = [&](const osg::Vec3f& p) {
                if (surface.mDeepWater(p))
                    return true;
                return checkFootprint(surface, p, [&](const HazardObject& hazard, const ESM::RefNum& ref) {
                    found = true;
                    return hazard.mName != plan.mTerrain
                        || (ref.isSet()
                            && std::find(plan.mTerrainObjects.begin(), plan.mTerrainObjects.end(), ref)
                                == plan.mTerrainObjects.end());
                });
            };
            auto previous = pos;
            for (const auto& wp : plan.mPath)
            {
                if (!groundPath.connects(previous, wp))
                    return Reason::UnsafeTerrain;
                previous = wp;
            }
            return found ? Reason::None : Reason::Changed;
        }

        // Re-sample the exact lip and landing after walking up to them. Do
        // not look for a different launch point under an existing approval.
        const WalkReach unused;
        Planner planner{ world, player, surface, unused, plan.mGoal, plan.mDepth,
            std::max(surface.mHalf.x(), surface.mHalf.y()) };
        if (plan.mBankStep)
        {
            const auto entry = planner.stepIn(plan.mLip, plan.mDirection);
            const auto offset = pos - plan.mLip;
            if (horizontal(offset) > 12.f || std::abs(offset.z()) > Constants::sStepSizeUp)
                return Reason::TakeoffChanged;
            if (!entry || (*entry - plan.mPath.front()).length2() >= 4.f)
                return Reason::ChannelChanged;
        }
        if (plan.mDescentAim)
        {
            const auto offset = pos - plan.mLip;
            if (surface.matchStep(pos, plan.mLip, 12.f) != WalkSurface::StepMatch::OnStep)
                return Reason::TakeoffChanged;
            const auto remaining = crossingEffects(player).mSlowFall;
            const auto hazard = [&](const auto& p) { return onHazard(surface, p); };
            // The feet can rest on the uphill corner of a slope. Match
            // the actual horizontal bearing but keep the landing at its
            // surveyed elevation, independent of the height of that corner.
            const auto aim = *plan.mDescentAim + osg::Vec3f(offset.x(), offset.y(), 0.f);
            const auto forecast = plan.mRim
                ? rimLanding(planner, pos, plan.mDirection, hazard, remaining)
                : forecastLanding(planner, pos, aim, hazard, remaining.mSeconds, plan.mWater > 0.f);
            if (forecast && !plan.sameSill(forecast->mSill, offset))
            {
                Log(Debug::Info) << "[a11y] autowalk changed sill planned=" << plan.mSill
                                 << " measured=" << forecast->mSill << " rise=" << offset.z()
                                 << " offset=" << horizontal(offset);
                return Reason::TakeoffChanged;
            }
            if (!forecast || (forecast->mFeet - plan.mPath.front()).length() > planner.mRadius)
            {
                Log(Debug::Info) << "[a11y] autowalk changed landing at takeoff offset=" << horizontal(offset)
                                 << " rise=" << offset.z()
                                 << " drift=" << (forecast ? (forecast->mFeet - plan.mPath.front()).length() : -1.f);
                return Reason::LandingChanged;
            }
            const float allowed = plan.mDrop + (plan.mRim ? 0.f : Constants::sStepSizeUp);
            if (forecast->mDrop > allowed
                || (plan.mWater == 0.f && !plan.mEffects.mSlowFall.covers(plan.mDescentSeconds)
                    && predictFallDamage(player, forecast->mDrop + forecast->mSill) > plan.mDamage))
                return Reason::RiskChanged;
            // Use the same jump timing as the verified launch.
            plan.mSill = forecast->mSill;
            return Reason::None;
        }
        if (plan.mDrop > 0.f)
        {
            CrossingPlan fresh;
            fresh.mEffects = plan.mEffects;
            fresh.mSlopeStart = plan.mSlopeStart;
            auto edge = plan.mSlopeStart ? plan.mLip : plan.mLip - plan.mDirection * (planner.mRadius * 1.5f);
            if (!plan.mSlopeStart && !planner.takeoff(fresh, edge, plan.mLip, plan.mDirection))
                return Reason::TakeoffChanged;
            const auto offset = pos - edge;
            if (horizontal(offset) > 12.f || std::abs(offset.z() - plan.mTakeoffRise) > Constants::sStepSizeUp
                || std::abs(fresh.mSill - plan.mSill) > 2.f)
            {
                Log(Debug::Info) << "[a11y] autowalk takeoff offset=" << horizontal(offset) << " height=" << offset.z()
                                 << " rise=" << plan.mTakeoffRise << " sill=" << plan.mSill
                                 << " current=" << fresh.mSill;
                return Reason::TakeoffChanged;
            }
            if (!planner.descend(fresh, edge, plan.mLip, plan.mDirection) || std::abs(fresh.mDrop - plan.mDrop) > 2.f
                || std::abs(fresh.mTakeoffRise - plan.mTakeoffRise) > 2.f || fresh.mSlope != plan.mSlope
                || fresh.mSlopeLanding != plan.mSlopeLanding
                || surface.mDeepWater(fresh.mPath.front()) != (plan.mWater > 0.f))
                return Reason::LandingChanged;
            fresh.mApproach.push_back(edge);
            if (!planner.flight(fresh) || fresh.mPath.size() > plan.mPath.size()
                || !std::equal(fresh.mPath.begin(), fresh.mPath.end(), plan.mPath.begin(),
                    [](const auto& a, const auto& b) { return (a - b).length2() < 4.f; }))
                return Reason::LandingChanged;
            return Reason::None;
        }
        // Check the channel entry and the bank again before leaving land.
        const auto& entry = plan.mPath.front();
        if (!plan.mEffects.mLevitate.active() && !planner.channel().step(entry, entry, true))
            return Reason::ChannelChanged;
        const auto& bank = plan.mPath.back();
        return plan.mDepth > 0.f || surface.step(bank, bank, true) ? Reason::None : Reason::ChannelChanged;
    }

    std::optional<osg::Vec3f> interactionStep(
        const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& goal, const WalkReach& reachable)
    {
        auto forward = goal - position;
        forward.z() = 0.f;
        const float radius = std::min(surface.mHalf.x(), surface.mHalf.y());
        if (forward.normalize() < radius || surface.mDeepWater(position))
            return std::nullopt;
        auto safe = surface;
        safe.mDeepWater = [&](const osg::Vec3f& p) { return surface.mDeepWater(p) || onHazard(surface, p); };
        // The middle of a door can be occluded even at the mesh endpoint.
        // Try one step towards either side as well. Require actual activation
        // reach and support under the entire stance for every candidate.
        const osg::Vec3f right(forward.y(), -forward.x(), 0.f);
        for (const float side : { 0.f, 1.f, -1.f })
        {
            auto direction = forward + right * side;
            direction.normalize();
            for (const float scale : { 1.f, 0.6f })
            {
                const auto step = safe.step(position, position + direction * (radius * scale), true);
                if (step && reachable(*step) && safe.connects(position, *step) && safe.canLandFrom(position, *step))
                    return step;
            }
        }
        return std::nullopt;
    }

    std::optional<osg::Vec3f> approachSideStep(
        const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& next, float fallbackSide)
    {
        // A corner of the foot can catch a low step below the body cast.
        // Move at most one body width and rejoin the very same waypoint.
        auto forward = next - position;
        forward.z() = 0.f;
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        const float distance = forward.normalize();
        // Once stalled we may already be pressing against the lip of
        // the next step. There must still be a direction to rejoin it.
        if (distance < (fallbackSide == 0.f ? radius : 1.f)
            || (fallbackSide != 0.f
                && (distance > 3 * radius || std::abs(next.z() - position.z()) > Constants::sStepSizeUp)))
            return std::nullopt;
        const osg::Vec3f right(forward.y(), -forward.x(), 0.f);
        const auto corner = [&](float side) {
            const auto toe = position + right * side + osg::Vec3f(0, 0, Constants::sStepSizeUp * 0.25f);
            const auto hit = surface.mPhysics.castRay(toe, toe + forward * (2 * radius), solid);
            return hit.mHit ? (hit.mHitPos - toe).length() : 2 * radius;
        };
        const float left = corner(-radius);
        const float rightSpace = corner(radius);
        // The feet can also be caught on sloping ground with nothing
        // visible above the toe. Never walk into a wall across both feet.
        const bool clear = left == rightSpace && left == 2 * radius;
        if (left == rightSpace && (!clear || fallbackSide == 0.f))
            return std::nullopt;
        auto safe = surface;
        safe.mDeepWater = [&](const osg::Vec3f& p) { return surface.mDeepWater(p) || onHazard(surface, p); };
        const float preferred = clear ? std::copysign(1.f, fallbackSide) : (rightSpace > left ? 1.f : -1.f);
        for (const float side : { preferred, -preferred })
        {
            const auto checked = [&](float across, float back) -> std::optional<osg::Vec3f> {
                const auto point = position + (right * (side * across) - forward * back) * radius;
                const auto candidate = safe.step(position, point, true);
                if (candidate && safe.connects(position, *candidate) && safe.connects(*candidate, next))
                    return candidate;
                return std::nullopt;
            };
            for (const float across : { 1.f, 1.75f })
                if (auto step = checked(across, 0.25f))
                    return step;
            // Re-enter a narrow turn from further back when both walls
            // are too close for a purely lateral correction.
            if (fallbackSide != 0.f)
                if (auto step = checked(1.f, 1.5f))
                    return step;
            if (!clear)
                break;
        }
        return std::nullopt;
    }

    bool supportedOnLanding(const WalkSurface& surface, const MWWorld::Ptr& player, const osg::Vec3f& position,
        const osg::Vec3f& landing, const osg::Vec3f& direction)
    {
        // The feet can rest on the forecast ledge while a ray down the
        // centre hits the steep face immediately beyond it. Only consider
        // the approved landing under the player's current footprint.
        const auto offset = position - landing;
        if (offset * direction < 0.f || horizontal(offset) >= std::min(surface.mHalf.x(), surface.mHalf.y())
            || std::abs(offset.z()) > 4.f || surface.mDeepWater(position) || onHazard(surface, position))
            return false;
        const auto support = surface.step(position, landing, true);
        if (!support || std::abs(support->z() - position.z()) > Constants::sStepSizeUp || onHazard(surface, *support))
            return false;

        // A tiny velocity preserves the facing of the collision shape.
        // Confirm that the whole body remains supported without sliding.
        // This preview never sends input to the player.
        std::array<MWPhysics::WalkSample, 8> samples;
        return surface.mPhysics.previewWalk(player, position, direction * 0.1f, { samples, 0.f })
            && std::all_of(samples.begin(), samples.end(), [&](const auto& step) {
                   return step.mGrounded && !step.mSteep && (step.mFeet - position).length2() < 1.f;
               });
    }

    bool canWalkToBank(const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& bank)
    {
        auto shore = surface;
        shore.mDeepWater = [&](const osg::Vec3f& p) { return surface.mDeepWater(p) || onHazard(surface, p); };
        return !shore.mDeepWater(position) && !shore.mDeepWater(bank) && shore.step(position, position, true)
            && shore.connects(position, bank);
    }

    bool atWalkableBank(
        const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& bank, const osg::Vec3f* next)
    {
        // Feet can already be on the bank while the centre of the body
        // is still in the shallows. Require a continuous, supported walk
        // to the very same exit. No second water entry or change of level.
        const float radius = std::min(surface.mHalf.x(), surface.mHalf.y());
        // An early exit can leave a swimming point behind the player's
        // feet. Bypass that point only within a radius and with a dry
        // connection to the next real waypoint on the same bank.
        if (next)
        {
            if (horizontal(position - bank) > radius || std::abs(position.z() - bank.z()) > Constants::sStepSizeUp
                || surface.mDeepWater(*next))
                return false;
        }
        // The last leg of a swim can include several uphill wading
        // steps. Once standing, check each step to the approved bank
        // instead of requiring a single step up for the whole stretch.
        else if ((position - bank).length() > 2 * surface.mHalf.z())
            return false;
        return canWalkToBank(surface, position, next ? *next : bank);
    }

    std::deque<osg::Vec3f> swimDetour(const Crossing& crossing, const osg::Vec3f& pos, float radius,
        const std::function<bool(const osg::Vec3f&, const osg::Vec3f&)>& clear, bool wading)
    {
        const auto& plan = crossing.mPlan;
        const auto& points = plan.mPath;
        if (!crossing.mCommitted || points.empty() || plan.mWater <= 0.f || plan.mDrop > 0.f
            || plan.mEffects.hasTimedEffect() || plan.mEffects.mLevitate.active()
            || plan.mEffects.mWaterWalking.active() || radius <= 0.f)
            return {};
        const float remaining = remainingWalkDistance(pos, points);
        if (remaining + 10 * radius >= crossing.mDetouredAt)
            return {};

        // Wading can interrupt a swim before the dive. Do not start
        // a dive early or step around the original entry.
        if (wading
            && (!crossing.mConfirmed || !crossing.mLeftBank || plan.mDepth <= 0.f
                || points.size() <= plan.divePoints() + 1))
            return {};
        // Before reaching the dive, a swimmer can go round an actor
        // using the same surface detour as a shore-to-shore crossing.
        // Leave the entire dive, including its surface start, in place.
        const bool beforeDive
            = !wading && crossing.mConfirmed && crossing.mLeftBank && points.size() > plan.divePoints() + 1;
        if (plan.mDepth > 0.f && !beforeDive)
        {
            // A swimmer can catch a shoulder just before the dive. A
            // wader can catch a foot on a much earlier surface turn.
            if (!wading && points.size() != plan.divePoints() + 1)
                return {};
            auto forward = points.front() - pos;
            forward.z() = 0.f;
            const float length = forward.normalize();
            const float minimum = wading ? CrossingPlan::sApproachTolerance : radius;
            if (length < minimum || (!wading && length > 5.f * radius))
                return {};
            const osg::Vec3f side(forward.y(), -forward.x(), 0.f);
            // On a long surface leg, rejoin its original heading nearby.
            const bool longLeg = wading && length > 5 * radius;
            const auto join = longLeg ? pos + (points.front() - pos) * (3 * radius / length) : points.front();
            const float lead = wading ? std::min(length / 2, radius) : length / 2;
            for (const float width : { 1.f, 1.5f, 2.f, 2.5f, 0.75f })
            {
                if (!wading && width < 1.f)
                    break;
                for (const float sign : { 1.f, -1.f })
                {
                    const auto lateral = side * (sign * width * radius);
                    // A fixed corner can block every forward step from
                    // the snag. Try leaving it sideways or with a small
                    // backstep while still standing on the bottom.
                    for (const float along : { lead, 0.f, -radius / 2 })
                    {
                        if (!wading && along <= 0.f)
                            break;
                        const auto bend = pos + lateral + forward * along;
                        if (!clear(pos, bend))
                            continue;
                        const bool direct = clear(bend, join);
                        // A shoal can occupy the turn itself. Only bypass a
                        // nearby surface point, with a checked connection
                        // entirely inside the same channel. Always preserve
                        // the start of the dive and all submerged turns.
                        std::optional<osg::Vec3f> across;
                        if (!direct)
                        {
                            if (!wading || length > 2 * radius || horizontal(points[1] - pos) > 5 * radius)
                                continue;
                            if (!clear(bend, points[1]))
                            {
                                // Turning back immediately can cut the same
                                // corner that caught the player's foot. Try
                                // keeping the offset until past the corner.
                                across = pos + lateral + forward * (length + radius);
                                if (!clear(bend, *across) || !clear(*across, points[1]))
                                    continue;
                            }
                        }
                        auto route = points;
                        if (!direct)
                            route.pop_front();
                        if (across)
                            route.push_front(*across);
                        if (longLeg)
                            route.push_front(join);
                        route.push_front(bend);
                        return route;
                    }
                }
            }
            return {};
        }

        // An actor can occupy the turn itself. Rejoin the same line
        // just beyond it. Always leave the original exit in the plan.
        const bool atTurn = horizontal(points.front() - pos) < 5 * radius;
        if (atTurn && points.size() < 2)
            return {};
        const auto& start = atTurn ? points.front() : pos;
        const auto& end = atTurn ? points[1] : points.front();
        auto forward = end - start;
        if (forward.normalize() < 5 * radius)
            return {};
        const auto join = start + forward * (5 * radius);
        auto heading = join - pos;
        heading.z() = 0.f;
        if (heading.normalize() < 4 * radius || horizontal(join - pos) > 10 * radius)
            return {};
        const osg::Vec3f side(heading.y(), -heading.x(), 0.f);
        for (const float sign : { 1.f, -1.f })
        {
            const auto across = side * (sign * 3.5f * radius);
            const auto first = pos + across;
            const auto second = join + across - heading * (1.5f * radius);
            if (!clear(pos, first) || !clear(first, second) || !clear(second, join))
                continue;
            std::deque<osg::Vec3f> route{ first, second, join };
            route.insert(route.end(), points.begin() + (atTurn ? 1 : 0), points.end());
            if (remainingWalkDistance(pos, route) <= remaining + 6 * radius)
                return route;
        }
        return {};
    }

    std::deque<osg::Vec3f> swimDetour(const MWWorld::Ptr& player, const Crossing& crossing)
    {
        auto& world = *MWBase::Environment::get().getWorld();
        const auto surface = walkSurface(world, player);
        const auto pos = player.getRefData().getPosition().asVec3();
        const bool wading = !world.isSwimming(player);
        if (world.isSubmerged(player) || (wading ? !world.isOnGround(player) : !surface.mDeepWater(pos)))
            return {};
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        const WalkReach unused;
        Planner planner{ world, player, surface, unused, crossing.mPlan.mGoal, 0.f, radius };
        const auto channel = planner.channel();
        auto open = channel;
        if (wading)
        {
            // Stay in the same channel, even at the high point of a shoal.
            open.mDeepWater = [&](const auto& p) {
                const auto level = planner.waterInScene(p);
                return !level || p.z() >= *level || channel.mDeepWater(p) || onHazard(surface, p);
            };
            if (open.mDeepWater(pos) || world.isWalkingOnWater(player))
            {
                Log(Debug::Info) << "[a11y] autowalk wading step outside channel";
                return {};
            }
            int tried = 0;
            int previews = 0;
            int rejoins = 0;
            auto route = swimDetour(
                crossing, pos, radius,
                [&](const auto& from, const auto& to) {
                    const bool departing = from == pos;
                    if (departing)
                        ++tried;
                    else
                        ++rejoins;
                    if (!open.connects(from, to))
                        return false;
                    if (!departing)
                        return true;
                    ++previews;
                    // The centre line alone missed the obstruction. Test a
                    // grounded departure with the full collision shape too.
                    auto direction = to - from;
                    direction.z() = 0.f;
                    direction.normalize();
                    bool clear = false;
                    const auto stop = [&](std::span<const MWPhysics::WalkSample> path) {
                        const auto& next = path.back();
                        if (!next.mGrounded || next.mSteep || open.mDeepWater(next.mFeet))
                            return true;
                        clear = horizontal(next.mFeet - to) < CrossingPlan::sApproachTolerance;
                        return clear || (next.mFeet - to) * direction > 0.f;
                    };
                    std::array<MWPhysics::WalkSample, 36> preview;
                    return surface.mPhysics.previewWalk(
                               player, from, direction * groundSpeed(player), { preview, 0.f, {}, stop })
                        && clear;
                },
                true);
            Log(Debug::Info) << std::dec << "[a11y] autowalk wading step radius=" << radius << " attempts=" << tried
                             << " previews=" << previews << " rejoins=" << rejoins << " clear=" << !route.empty();
            return route;
        }
        open.mDeepWater
            = [&](const auto& p) { return !surface.mDeepWater(p) || channel.mDeepWater(p) || onHazard(surface, p); };
        return swimDetour(crossing, pos, radius, [&](const auto& from, const auto& to) {
            const auto level = open.mWaterFloor(to);
            return level && std::abs(to.z() - *level) < 8.f && planner.clearPassage(from, to)
                && open.connects(from, to);
        });
    }

    bool canWadePastTurn(const Crossing& crossing, const WalkSurface& channel, const osg::Vec3f& position)
    {
        const auto& plan = crossing.mPlan;
        const auto& points = plan.mPath;
        // A raised bottom can give the character footing in the middle of
        // a swim. Never skip the entry, a landing or the start of the dive.
        if (!crossing.mConfirmed || !crossing.mCommitted || !crossing.mLeftBank || plan.mWater <= 0.f
            || plan.mDepth <= 0.f || plan.mDrop > 0.f || points.size() <= plan.divePoints() + 1
            || plan.mEffects.mWaterWalking.active())
            return false;
        const float radius = std::min(channel.mHalf.x(), channel.mHalf.y());
        const float distance = horizontal(points.front() - position);
        const float next = horizontal(points[1] - position);
        if (std::abs(points.front().z() - position.z()) > Constants::sStepSizeUp)
            return false;
        // A step around a snag can carry the player over one short
        // turn onto the next. If already there, never turn back into
        // the obstruction. The driver still checks the next turn.
        if (distance <= 2 * radius && next < CrossingPlan::sApproachTolerance
            && std::abs(points[1].z() - position.z()) <= Constants::sStepSizeUp)
            return !channel.mDeepWater(position);
        return distance <= 0.5f * radius && next <= 2.f * radius && channel.connects(position, points[1]);
    }

    bool canRoundCrossingTurn(const MWWorld::Ptr& player, const Crossing& crossing)
    {
        // Never skip a takeoff or landing. A dive still starts at the
        // approved part of the channel and keeps all its underwater turns.
        const auto& plan = crossing.mPlan;
        const auto& points = crossing.mCommitted ? plan.mPath : plan.mApproach;
        const bool atDive = crossing.atDiveTurn();
        if (crossing.mCommitted && points.size() > 1 && (atDive || points.size() <= plan.divePoints()))
        {
            // Water motion can slide a shoulder clear of a turn. A
            // swimmer may also touch the wall just short of the last
            // surface turn. Recheck the full outgoing sweep from here.
            auto& world = *MWBase::Environment::get().getWorld();
            const auto surface = walkSurface(world, player);
            const auto pos = player.getRefData().getPosition().asVec3();
            const auto radius = std::max(surface.mHalf.x(), surface.mHalf.y());
            // The first step off the bank must really get the player
            // afloat. Later a foot can graze the bottom at the dive turn.
            // Keep the turn at swimming depth and check the whole stroke.
            const bool touching = atDive && crossing.mLeftBank && plan.mBankStep && world.isOnGround(player)
                && std::abs(pos.z() - points.front().z()) <= 2 * MWPhysics::sGroundOffset;
            if ((!world.isSwimming(player) && !touching) || !surface.mDeepWater(pos)
                || (pos - points.front()).length() > radius)
                return false;
            if (atDive && (points[1] - pos).length2() > (points[1] - points.front()).length2())
                return false;
            const WalkReach unused;
            Planner planner{ world, player, surface, unused, plan.mGoal, plan.mDepth, radius };
            if (!planner.clearPassage(pos, points[1]))
                return false;
            Log(Debug::Info) << "[a11y] autowalk rechecked dive turn surface=" << atDive
                             << " offset=" << (pos - points.front()).length();
            return true;
        }
        if (points.empty() || (!crossing.mCommitted && points.size() == 1)
            || (crossing.mCommitted
                && (plan.mWater <= 0.f || plan.mDrop > 0.f
                    || (plan.mDepth > 0.f && points.size() <= plan.divePoints() + 1))))
            return false;
        auto& world = *MWBase::Environment::get().getWorld();
        const auto surface = walkSurface(world, player);
        const auto pos = player.getRefData().getPosition().asVec3();
        const bool deep = surface.mDeepWater(pos);
        if (points.size() == 1)
        {
            if (!world.isOnGround(player) || world.isSwimming(player) || plan.mEffects.mWaterWalking.active())
                return false;
            const auto& bank = points.front();
            const bool connected = atWalkableBank(surface, pos, bank);
            Log(Debug::Info) << "[a11y] autowalk wading exit connected=" << connected
                             << " remaining=" << (pos - bank).length() << " rise=" << bank.z() - pos.z()
                             << " deep=" << deep << " footing=" << surface.step(pos, pos, true).has_value();
            return connected;
        }

        const float radius = std::min(surface.mHalf.x(), surface.mHalf.y());
        const float distance = horizontal(pos - points.front());
        const bool atNext = plan.mDepth > 0.f && crossing.mLeftBank && crossing.mCommitted
            && horizontal(pos - points[1]) < CrossingPlan::sApproachTolerance;
        if (distance > (deep || atNext ? 2.f : 1.f) * radius
            || std::abs(pos.z() - points.front().z()) > Constants::sStepSizeUp)
            return false;
        const bool wetPoint = surface.mDeepWater(points.front());
        if (deep && (!wetPoint || !crossing.mCommitted))
            return false;
        if (!deep && wetPoint)
        {
            // The uphill edge of the body may find footing while the
            // centre of the planned swim is still over deep water.
            if (!crossing.mCommitted || !world.isOnGround(player) || world.isSwimming(player)
                || plan.mEffects.mWaterWalking.active())
                return false;
            if (plan.mDepth > 0.f)
            {
                if (!surface.mDeepWater(points[1]))
                    return false;
            }
            else if (atWalkableBank(surface, pos, points.front(), &points[1]))
                return true;
        }
        else if (!deep)
        {
            // A foot can meet a bank or a step before the centre
            // reaches a turn. Require continuous dry support to the next
            // point. Do not cut across an entry or replace a swim exit.
            if (!world.isOnGround(player) || plan.mEffects.mWaterWalking.active())
                return false;
            auto shore = surface;
            shore.mDeepWater = [&](const osg::Vec3f& p) { return surface.mDeepWater(p) || onHazard(surface, p); };
            return shore.connects(pos, points[1]);
        }

        const WalkReach unused;
        Planner planner{ world, player, surface, unused, plan.mGoal, plan.mDepth,
            std::max(surface.mHalf.x(), surface.mHalf.y()) };
        const auto channel = planner.channel();
        // Wading is still part of the confirmed channel. Never use a wet
        // shortcut from dry ground or cross another bank on the way.
        const auto inWater = [&](const osg::Vec3f& p) {
            const auto level = planner.waterInScene(p);
            return level && p.z() < *level;
        };
        if (!deep && !inWater(pos))
            return false;
        auto turn = channel;
        turn.mDeepWater = [&](const osg::Vec3f& p) {
            if (!deep && !inWater(p) && (plan.mDepth > 0.f || horizontal(p - points[1]) > 1.f))
                return true;
            return (deep && distance > 0.5f * radius && !surface.mDeepWater(p)) || channel.mDeepWater(p)
                || onHazard(surface, p);
        };
        if (!deep && plan.mDepth > 0.f)
        {
            const bool clear = canWadePastTurn(crossing, turn, pos);
            Log(Debug::Info) << "[a11y] autowalk wading turn before dive clear=" << clear << " offset=" << distance
                             << " remaining=" << points.size();
            return clear;
        }
        return turn.connects(pos, points[1]);
    }

    std::optional<osg::Vec3f> channelOrigin(const WalkSurface& channel, const osg::Vec3f& position, bool wading)
    {
        const auto swim = channel.mWaterFloor(position);
        if (!swim)
            return {};
        // Water Walking can expire over a shallow patch. The swimmer's
        // normal depth can be below the floor where the actor just settled.
        if (wading)
        {
            const auto floor = channel.step(position, position, true);
            if (!floor || std::abs(position.z() - floor->z()) > Constants::sStepSizeUp || onHazard(channel, *floor))
                return {};
            return floor;
        }
        return osg::Vec3f(position.x(), position.y(), *swim);
    }

    std::optional<CrossingPlan> remainingWaterCrossing(const MWWorld::Ptr& player, const CrossingPlan& old)
    {
        if ((old.mWater <= 0.f && old.mDepth <= 0.f) || old.mPath.empty())
            return std::nullopt;
        auto& world = *MWBase::Environment::get().getWorld();
        const auto surface = walkSurface(world, player);
        CrossingPlan plan;
        plan.mStart = player.getRefData().getPosition().asVec3();
        plan.mCell = player.getCell();
        plan.mGoal = old.mGoal;
        plan.mEffects = crossingEffects(player);
        plan.mDepth = old.mDepth;
        plan.mDiveTurns = old.mDiveTurns;
        plan.mPassage = old.mPassage;
        plan.mFromSearch = old.mFromSearch;
        plan.mResume = true;
        if ((plan.mDepth > 0.f && plan.mEffects.mWaterWalking.active()) || world.isSubmerged(player))
            return std::nullopt;
        // A changed water effect needs a fresh decision about the remaining
        // channel, never a new descent or a second trip across an island.
        const auto& cls = player.getClass();
        const float speed = plan.mEffects.mWaterWalking.active() ? cls.getWalkSpeed(player) : swimSpeed(player);
        if (speed <= 0.f)
            return std::nullopt;
        const WalkReach finish = [&](const osg::Vec3f& p) { return (p - old.mPath.back()).length() < 48.f; };
        Planner planner{ world, player, surface, finish, old.mPath.back(), old.mDepth,
            std::max(surface.mHalf.x(), surface.mHalf.y()) };
        const auto channel = planner.channel();
        const bool wading = world.isOnGround(player) && !world.isSwimming(player) && !world.isWalkingOnWater(player);
        const auto origin = channelOrigin(channel, plan.mStart, wading);
        if (!origin)
            return std::nullopt;
        auto last = *origin;
        for (auto it = old.mPath.begin(); it != old.mPath.end(); ++it)
        {
            if (static_cast<std::size_t>(old.mPath.end() - it) <= plan.divePoints())
            {
                if (!(plan.mPassage || plan.mFromSearch ? planner.clearPassage(last, *it)
                                                        : planner.clearDive(last, *it)))
                    return std::nullopt;
            }
            else
            {
                if (!channel.connects(last, *it))
                {
                    Log(Debug::Info) << "[a11y] autowalk remaining channel blocked from=" << last.x() << "," << last.y()
                                     << "," << last.z() << " to=" << it->x() << "," << it->y() << "," << it->z();
                    // A swimmer can fit under a beam that a water walker
                    // cannot. Only a *new* effect can trigger another offer.
                    // On confirmation require the exact channel as usual.
                    if (plan.mDepth > 0.f || !plan.mEffects.mWaterWalking.active()
                        || old.mEffects.mWaterWalking.active() || !surface.mDeepWater(*origin))
                        return std::nullopt;
                    plan.mPath.clear();
                    plan.mWater = 0.f;
                    if (!planner.followChannel(plan, *origin, old.mPath, 0.f) || !plan.mApproach.empty()
                        || plan.mPath.empty() || !finish(plan.mPath.back())
                        || !canWalkToBank(surface, plan.mPath.back(), old.mPath.back()))
                        return std::nullopt;
                    Log(Debug::Info) << "[a11y] autowalk water walking detour to the same bank";
                    break;
                }
                plan.mWater += horizontal(*it - last);
            }
            plan.mPath.push_back(*it);
            last = *it;
        }
        plan.mSeconds = 2.f + (plan.mWater + plan.diveDistance()) / speed;
        if (!canDive(player, plan))
            return std::nullopt;
        return plan;
    }

    namespace
    {
        bool assess(const MWWorld::Ptr& player, CrossingPlan& plan, WalkBlockage::Type& failure,
            float priorDistance = 0.f, float priorDamage = 0.f)
        {
            const auto& world = *MWBase::Environment::get().getWorld();
            const auto& cls = player.getClass();
            const auto& stats = cls.getCreatureStats(player);
            const float speed = plan.mEffects.mLevitate.active()
                ? cls.getMaxSpeed(player)
                : std::min(cls.getWalkSpeed(player), cls.getSwimSpeed(player));
            if (speed <= 0.f || cls.getMaxSpeed(player) <= 0.f || plan.mPath.empty())
                return false;
            if (stats.getFatigue().getCurrent() <= 5.f)
            {
                failure = WalkBlockage::Type::Fatigue;
                return false;
            }
            auto prev = plan.mStart;
            plan.mSeconds = 2.f + priorDistance / speed;
            for (const auto& p : plan.mApproach)
            {
                plan.mSeconds += (p - prev).length() / speed;
                prev = p;
            }
            const float crest = std::max(prev.z() + plan.mTakeoffRise, plan.mLip.z());
            // Slowfall only needs to last through contact with the water or
            // ground. Include travel across the slope and allow for vertical drag.
            if (plan.mDrop > 0.f)
            {
                plan.mDescentSeconds = plan.mSeconds + (plan.mPath.front() - prev).length() / speed;
                const auto slow = plan.mEffects.mSlowFall;
                if (slow.active() && std::isfinite(slow.mSeconds))
                {
                    // MovementSolver damps downward inertia after each gravity step.
                    const float drag = std::min(1.f, slow.mMagnitude * 0.005f);
                    const float terminal
                        = Constants::GravityUnits * world.getPhysicsFrameRateDt() * (1.f - drag) / drag;
                    plan.mDescentSeconds += terminal > 0.f ? (plan.mDrop + plan.mSill) / terminal
                                                           : std::numeric_limits<float>::infinity();
                }
            }
            for (const auto& p : plan.mPath)
            {
                plan.mSeconds += (p - prev).length() / speed;
                prev = p;
            }
            if (!canDive(player, plan))
            {
                failure = WalkBlockage::Type::Breath;
                return false;
            }
            if (plan.mEffects.mLevitate.active() && !plan.mEffects.mLevitate.covers(plan.mSeconds))
            {
                failure = WalkBlockage::Type::Flight;
                return false;
            }
            if (plan.mDrop > 0.f && !plan.mEffects.mSlowFall.covers(plan.mDescentSeconds)
                && !plan.mEffects.mLevitate.covers(plan.mSeconds)
                && (plan.mWater == 0.f || plan.mSlope || plan.mEffects.mWaterWalking.active()))
            {
                const float height = plan.mDrop + plan.mSill;
                plan.mDamage = predictFallDamage(player, height);
                if (plan.mSlopeLanding)
                {
                    // Allow for a second fall all the way from this footing
                    // to water level, even if the rest is a walkable slope.
                    const float first = crest + plan.mSill - plan.mSlopeLanding->z();
                    plan.mDamage = predictFallDamage(player, first) + predictFallDamage(player, height - first);
                }
                if (plan.mDamage + priorDamage >= stats.getHealth().getCurrent())
                {
                    failure = WalkBlockage::Type::LethalDrop;
                    return false;
                }
            }
            return true;
        }

        // A discontinuity in a sampled edge may be a gap, a drop or a
        // wall. Both launch types must prove a takeoff and an actual landing.
        std::unique_ptr<CrossingPlan> launchAt(const Planner& planner, const CrossingPlan& initial,
            const osg::Vec3f& from, osg::Vec3f lip, const osg::Vec3f& dir, float distance, float damage,
            bool obstructed, WalkBlockage::Type& failure)
        {
            const auto& land = planner.mLand;
            const auto& player = planner.mPlayer;
            const auto radius = planner.mRadius;
            CrossingPlan plan;
            if (obstructed)
            {
                const auto edge = planner.raisedLip(lip, dir);
                if (!edge)
                    return {};
                lip = *edge;
            }
            plan.mStart = from;
            plan.mEffects = initial.mEffects;
            plan.mLip = lip;
            plan.mDirection = dir;
            auto edge = lip - dir * (radius + 4.f);
            if (!obstructed && !plan.mEffects.mLevitate.active() && !plan.mEffects.mWaterWalking.active())
            {
                const auto level = planner.waterInScene(lip);
                if (level && lip.z() - *level <= Constants::sStepSizeUp)
                {
                    if (planner.mStats)
                        ++planner.mStats->mBankProbes;
                    if (const auto entry = planner.bankEntry(from, edge, dir, plan.mLip))
                    {
                        if (planner.mStats)
                            ++planner.mStats->mBankSteps;
                        plan.mBankStep = true;
                        plan.mApproach.push_back(plan.mLip);
                        plan.mPath.push_back(*entry);
                        plan.mWater = horizontal(*entry - plan.mLip);
                        if (!assess(player, plan, failure, distance, damage))
                            return {};
                        return std::make_unique<CrossingPlan>(std::move(plan));
                    }
                }
            }
            if (const auto gap = obstructed ? std::nullopt : playerGap(player, land, edge, dir))
            {
                plan.mGap = gap->mWidth;
                plan.mPath.push_back(gap->mRunout);
            }
            else
            {
                edge = lip - dir * (radius * 1.5f);
                if (!planner.takeoff(plan, edge, lip, dir) || !planner.descend(plan, edge, lip, dir))
                {
                    // A continuous steep bank has no launch lip. It can
                    // occur well into a walk, including after another swim.
                    // Keep the entire slope and exit under one assessment.
                    // A point on a slope is not necessarily a place where
                    // the whole character can stand. Do not divide a dangerous
                    // descent into a walk and a shorter fall on that basis.
                    if (obstructed || plan.mSill > 0.f || !land.step(lip, lip, true) || !land.canLandFrom(lip, lip))
                        return {};
                    edge = lip;
                    plan.mSlopeStart = true;
                    if (!planner.descend(plan, edge, lip, dir))
                        return {};
                }
                if (plan.mDrop <= 0.f || (obstructed && plan.mSill <= 0.f))
                    return {};
                // Only an actual entry into deep water protects a drop.
                // The connected swim distance is measured during reconstruction.
                if (land.mDeepWater(plan.mPath.front()))
                    plan.mWater = 2 * radius;
            }
            if (!land.connects(from, edge) || terrainAt(land, edge).mContact != HazardContact::None)
                return {};
            plan.mApproach.push_back(edge);
            if (!assess(player, plan, failure, distance, damage))
                return {};
            return std::make_unique<CrossingPlan>(std::move(plan));
        }

        // Fast mesh corridors are proposals for the same journey. A swim
        // ending on the wrong island is not, on its own, a route to the goal.
        bool shortcut(Planner& planner, CrossingPlan& plan, const osg::Vec3f& direction, const CrossingPlan* offered,
            JourneyStats& stats)
        {
            if (planner.water(plan, plan.mStart, offered))
                return true;
            if (plan.mResume || (offered && !offered->mWaterGuide.empty()))
                return false;
            if (planner.gap(plan, direction))
                return true;
            return planner.findDescent(plan, direction, stats);
        }

        bool checkLeg(Planner& planner, CrossingPlan& plan, WalkBlockage::Type& failure)
        {
            CrossingPlan approach;
            // Check the approach and dry landing again, including proposals
            // from a mesh corridor that did not need a graph search.
            if (plan.mTerrain.empty() && !plan.mPath.empty() && plan.mDepth <= 0.f
                && onHazard(planner.mLand, plan.mPath.back()))
                return false;
            if (!plan.mApproach.empty()
                && checkTerrain(planner.mPlayer, plan.mApproach, approach) != TerrainRoute::Clear)
                return false;
            if (plan.mResume)
            {
                if (plan.mPath.empty() || !plan.mApproach.empty()
                    || (plan.mDepth <= 0.f && !planner.mLand.step(plan.mPath.back(), plan.mPath.back(), true)))
                    return false;
                const auto& player = planner.mPlayer;
                if (player.getClass().getCreatureStats(player).getFatigue().getCurrent() <= 5.f)
                {
                    failure = WalkBlockage::Type::Fatigue;
                    return false;
                }
                if (!canDive(player, plan))
                {
                    failure = WalkBlockage::Type::Breath;
                    return false;
                }
                const auto remaining = remainingWaterCrossing(planner.mPlayer, plan);
                if (!remaining)
                    return false;
                plan = *remaining;
                return true;
            }
            if (!planner.flight(plan) || !assess(planner.mPlayer, plan, failure))
                return false;
            const auto& actor = planner.mPlayer.getClass().getCreatureStats(planner.mPlayer);
            if (plan.mFurther.mCount && plan.mDamage + plan.mFurther.mDamage >= actor.getHealth().getCurrent())
            {
                failure = WalkBlockage::Type::LethalDrop;
                return false;
            }
            return true;
        }

        // A map update can change the best route while the warning is
        // paused. Recompute the proposed crossing and onward connection
        // before looking for a new one. The guide grants no permission.
        bool recheckCrossing(Planner& planner, const JourneyGraph& graph, const CrossingPlan& offered,
            CrossingPlan& plan, WalkBlockage::Type& failure)
        {
            const auto failed = [](const char* check) {
                Log(Debug::Info) << "[a11y] autowalk could not recheck crossing check=" << check;
                return false;
            };
            if (plan.mEffects.mLevitate.active() || offered.mEffects.mLevitate.active())
                return false;
            plan.mFromSearch = true;
            plan.mLip = offered.mLip;
            plan.mDirection = offered.mDirection;
            plan.mSlopeStart = offered.mSlopeStart;
            plan.mDepth = planner.mDepth;
            if (offered.mDescentAim)
            {
                const auto landing = forecastLanding(
                    planner, plan.mLip, *offered.mDescentAim, graph.mHazard, plan.mEffects.mSlowFall.mSeconds, true);
                if (!landing)
                    return failed("water-landing");
                plan.mDescentAim = offered.mDescentAim;
                plan.mDrop = landing->mDrop;
                plan.mPath.push_back(landing->mFeet);
            }
            else if (offered.mDrop > 0.f)
            {
                auto edge = plan.mLip;
                if (plan.mSlopeStart)
                {
                    if (!graph.mLand.step(edge, edge, true) || !graph.mLand.canLandFrom(edge, edge))
                        return failed("footing");
                }
                else
                {
                    edge -= plan.mDirection * (1.5f * planner.mRadius);
                    if (!planner.takeoff(plan, edge, plan.mLip, plan.mDirection))
                        return failed("takeoff");
                }
                const auto& start = offered.mApproach.empty() ? plan.mStart : offered.mApproach.back();
                if ((edge - start).length2() >= 4.f)
                    return failed("approach-end");
                if (!planner.descend(plan, edge, plan.mLip, plan.mDirection))
                    return failed("landing");
            }
            if (offered.mBankStep)
            {
                const auto entry = planner.stepIn(plan.mLip, plan.mDirection);
                if (!entry)
                    return failed("bank-step");
                plan.mBankStep = true;
                plan.mPath.push_back(*entry);
            }
            if (!retraceCrossing(graph, offered, plan))
                return failed("approach-or-channel");
            if (plan.mDepth > 0.f)
            {
                if (plan.mPath.empty() || !planner.mReachable(offered.mPath.back()))
                    return failed("dive-end");
                plan.mDiveTurns = offered.mDiveTurns;
                plan.mPassage = offered.mPassage;
                for (auto i = offered.mPath.size() - offered.divePoints(); i < offered.mPath.size(); ++i)
                {
                    if (!planner.clearPassage(plan.mPath.back(), offered.mPath[i]))
                        return failed("dive");
                    plan.mPath.push_back(offered.mPath[i]);
                }
            }
            else if (!planner.onward(plan.mPath.back()))
            {
                if (!retraceWalk(graph, offered, plan.mPath.back()))
                    return failed("onward");
                Log(Debug::Info) << "[a11y] autowalk rechecked walk from landing points="
                                 << offered.mOnwardGuide.size();
            }
            return checkLeg(planner, plan, failure);
        }

        std::optional<CrossingPlan> search(Planner& planner, const CrossingPlan& initial, const CrossingPlan* offered,
            JourneyStats& stats, WalkBlockage::Type& failure, WalkGuides guides)
        {
            const auto& land = planner.mLand;
            auto dir = planner.mEnd - initial.mStart;
            dir.z() = 0.f;
            const float distance = dir.normalize();
            if (distance > Constants::CellSizeInUnits * 1.5f)
            {
                failure = WalkBlockage::Type::TooFar;
                return std::nullopt;
            }
            const auto channel = planner.channel();
            unsigned fieldSamples = 0;
            const auto hazards = hazardBounds(planner.mWorld, land);
            JourneyGraph graph{ land, channel,
                [&](const osg::Vec3f& p) {
                    const auto level = planner.waterInScene(p);
                    return !level || p.z() >= *level;
                },
                [&](const osg::Vec3f& p) {
                    if (!hazards.mayTouch(p))
                        return false;
                    ++stats.mHazardChecks;
                    return onHazard(land, p);
                },
                [&](const osg::Vec3f& p, bool swimming) {
                    if (planner.mDepth > 0.f)
                        return swimming && planner.diveTo(p, Planner::Dive::Diagonal).has_value();
                    return !swimming && planner.mReachable(p);
                },
                [&](const osg::Vec3f& from, const osg::Vec3f& lip, const osg::Vec3f& heading, float before,
                    float damage, bool obstructed) {
                    // A dangerous side branch says nothing about the destination.
                    // Give a safety reason only for a connected proposal.
                    auto local = WalkBlockage::Type::None;
                    auto step = launchAt(planner, initial, from, lip, heading, before, damage, obstructed, local);
                    if (local != WalkBlockage::Type::None)
                        ++stats.mRejected;
                    return step;
                },
                guides, [&](const osg::Vec3f& p) { return planner.route(p, planner.mEnd, amphibious); },
                [&](const osg::Vec3f& from, const osg::Vec3f& first, const osg::Vec3f& heading, float damage) {
                    return planner.crossField(from, first, heading, damage, stats, fieldSamples);
                } };

            // The ordinary walk and pathgrid have already failed. Give
            // supported ground away from either guide priority over hazards.
            if (!initial.mResume && planner.mDepth == 0.f)
            {
                const auto walk = findJourney(graph, initial.mStart, planner.mEnd, true, 192, stats);
                if (!walk.empty())
                {
                    auto plan = initial;
                    firstLeg(walk, plan);
                    plan.mFromSearch = true;
                    return plan;
                }
            }

            // A map update during the dry search may already have supplied
            // a walk. Avoid probing for ledges against an outdated corridor.
            if (stats.mRefresh || (!offered && guides.mRefresh && guides.mRefresh()))
            {
                stats.mRefresh = true;
                failure = WalkBlockage::Type::NavigationChanged;
                return std::nullopt;
            }
            const auto descentPlan = [&](WalkDescent& descent, bool wet) {
                auto plan = initial;
                plan.mApproach = std::move(descent.mApproach);
                plan.mLip = plan.mApproach.back();
                plan.mDescentAim = descent.mAim;
                plan.mDirection = descent.mAim - plan.mLip;
                plan.mDirection.z() = 0.f;
                plan.mDirection.normalize();
                if (wet)
                    plan.mWater = 2 * planner.mRadius;
                else
                    plan.mTakeoffRise = takeoffRise(land, plan.mLip);
                plan.mDrop = descent.mLanding.mDrop;
                plan.mSill = descent.mLanding.mSill;
                plan.mFurther = descent.mFurther;
                plan.mDescentGuide = std::move(descent.mGuide);
                plan.mPath.push_back(descent.mLanding.mFeet);
                plan.mFromSearch = true;
                plan.mIndirect = true;
                return plan;
            };
            const auto dryDescent = [&]() -> std::optional<CrossingPlan> {
                if (initial.mResume || planner.mDepth > 0.f || initial.mEffects.mLevitate.active())
                    return {};
                auto dry = land;
                dry.mDeepWater = [&](const auto& p) { return land.mDeepWater(p) || graph.mHazard(p); };
                unsigned unstable = 0;
                const auto probe = [&](const auto& from, auto& aim) {
                    return dryLanding(planner, from, aim, graph.mHazard, initial.mEffects.mSlowFall, unstable);
                };
                WalkMeshStats checks;
                const auto rim = [&](auto& from, const auto& dir, bool first) {
                    // Stepping up a low lip can carry the body beyond
                    // the takeoff before the player has stopped. If the
                    // approach touches it, start on clear ground behind it.
                    std::array<MWPhysics::WalkSample, 1> step;
                    if (land.mPhysics.previewWalk(planner.mPlayer, from, dir * groundSpeed(planner.mPlayer), { step })
                        && step.front().mGrounded && step.front().mFeet.z() - from.z() > Constants::sStepSizeUp / 2)
                    {
                        const auto behind = from - dir * (planner.mRadius / 2);
                        const auto rest = dry.step(behind, behind, true);
                        if (!rest || std::abs(rest->z() - from.z()) > Constants::sStepSizeUp)
                            return std::optional<WalkLanding>{};
                        from = *rest;
                    }
                    // On confirmation a different takeoff cannot use
                    // this approval. Recheck the selected launch and
                    // its onward path, including every lower shelf.
                    if (first && offered && (!offered->mRim || !offered->sameLaunch(from, dir)))
                        return std::optional<WalkLanding>{};
                    const auto& slow = initial.mEffects.mSlowFall;
                    auto landing = rimLanding(planner, from, dir, graph.mHazard, slow, &checks);
                    if (landing)
                    {
                        // Allow for a higher corner on the planned takeoff.
                        // At launch use the actual measured height instead.
                        landing->mDrop += Constants::sStepSizeUp;
                        if (!slow.active() || std::isfinite(slow.mSeconds))
                            landing->mDamage = predictFallDamage(planner.mPlayer, landing->mDrop + landing->mSill);
                    }
                    return landing;
                };
                // More tiles can arrive during the pause. Revalidate the
                // proposed walk, every landing and the final interaction
                // before trying to rediscover those edges on the new map.
                std::optional<WalkDescent> descent;
                if (offered && offered->mDescentGuide)
                {
                    descent = recheckGroundDescent(dry, initial.mStart, offered->mApproach, offered->mDescentGuide,
                        planner.mReachable, probe, rim, checks);
                    Log(Debug::Info) << std::dec << "[a11y] autowalk rechecked dry descent paths=" << checks.mPaths
                                     << " forecasts=" << checks.mSteps + checks.mRimProbes
                                     << " landings=" << checks.mLandings << " joined=" << checks.mJoined
                                     << " connected=" << descent.has_value();
                }
                if (!descent && guides.mGround && guides.mRoute)
                {
                    checks = {};
                    unstable = 0;
                    descent = findGroundDescent(*guides.mGround, dry, initial.mStart, planner.mEnd, planner.mReachable,
                        guides.mRoute, probe, checks, jumpAirSpeed(planner.mPlayer), rim);
                }
                stats.mLimited |= checks.mLimited;
                Log(Debug::Info) << std::dec << "[a11y] autowalk dry descent checked=" << checks.mChecked
                                 << " forecasts=" << checks.mSteps << " steepProbes=" << checks.mSteepProbes
                                 << " rims=" << checks.mRimProbes << " sills=" << checks.mSills
                                 << " tightSills=" << checks.mTightSills << " landings=" << checks.mLandings
                                 << " unstable=" << unstable << " corrections=" << checks.mCorrections
                                 << " joined=" << checks.mJoined << " corridors=" << checks.mPaths
                                 << " limited=" << checks.mLimited << " connected=" << descent.has_value();
                if (!descent)
                    return {};
                auto plan = descentPlan(*descent, false);
                plan.mRim = descent->mLanding.mRim;
                if (!checkLeg(planner, plan, failure))
                    return {};
                return plan;
            };
            if (offered && offered->mDescentAim && offered->mWater == 0.f && !offered->mDropsToWater)
                return dryDescent();
            // Recheck the proposed corridor first. Never substitute a
            // different channel when the player confirms a particular one.
            if (distance > 1.f && (!offered || !offered->mFromSearch))
            {
                auto plan = initial;
                if (shortcut(planner, plan, dir, offered, stats) && checkLeg(planner, plan, failure))
                    return plan;
                if (offered)
                {
                    if (failure == WalkBlockage::Type::None && !offered->mWaterGuide.empty())
                        failure = WalkBlockage::Type::ChannelChanged;
                    return std::nullopt;
                }
            }
            else if (distance > 1.f && offered && !offered->mDropsToWater
                && (offered->mDrop > 0.f || offered->mWater > 0.f) && !initial.mResume)
            {
                auto plan = initial;
                auto rejection = WalkBlockage::Type::None;
                if (recheckCrossing(planner, graph, *offered, plan, rejection))
                {
                    Log(Debug::Info) << "[a11y] autowalk rechecked " << (offered->mDrop > 0.f ? "descent" : "channel")
                                     << " same=" << offered->sameCrossing(plan) << " water=" << plan.mWater
                                     << " depth=" << plan.mDepth;
                    return plan;
                }
                // A second crossing may still require the whole graph. Keep
                // measured departures, including a newly connected landing.
                auto probe = initial;
                if (offered->mDrop > 0.f && planner.findDescent(probe, dir, stats))
                {
                    probe.mIndirect = !probe.mApproach.empty();
                    if (checkLeg(planner, probe, rejection) && offered->sameCrossing(probe))
                        return probe;
                }
                if (rejection != WalkBlockage::Type::None)
                    failure = rejection;
            }

            std::vector<CrossingPlan> departures;
            for (auto& departure : planner.mDepartures)
            {
                auto rejection = WalkBlockage::Type::None;
                if (assess(planner.mPlayer, departure, rejection))
                    departures.push_back(std::move(departure));
                else
                    ++stats.mRejected;
            }
            // Search beyond the mesh guides. Walk, water, jump and descent
            // successors share one queue and can all lead to further edges.
            stats.mLimited = false;
            // Count dive probes only from positions that were actually
            // connected to the start, excluding speculative mesh endpoints.
            planner.mStats = &stats;
            graph.mChannels = planner.mChannels;
            DiveSearch passage{ initial.mGoal, planner.mRadius,
                [&](const auto& from, const auto& to) { return planner.clearPassage(from, to); },
                [&](const auto& from) { return planner.diveTo(from, Planner::Dive::Passage); } };
            if (planner.mDepth > 0.f && !initial.mEffects.mLevitate.active())
                graph.mDive = &passage;
            // Confirming a series of descents still requires fresh checks
            // of every connection. Do not retry the unrelated surface
            // search that failed to find a way off the upper terrace.
            Journey journey;
            if (!offered || !offered->mDropsToWater)
                journey = findJourney(graph, initial.mStart, planner.mEnd, false, 768, stats, departures);
            // A high rim can be separated from the water by a rail on
            // every direct approach. Water reached from a different bank
            // may also be isolated from the target by a submerged wall.
            if (journey.empty() && !stats.mRefresh && graph.mDive && !initial.mResume && guides.mGround && guides.mRoute
                && initial.mStart.z() - planner.mEnd.z() > 2 * land.mHalf.z())
            {
                auto dry = land;
                dry.mDeepWater = [&](const auto& p) { return land.mDeepWater(p) || graph.mHazard(p); };
                const auto probe = [&](const auto& from, const auto& aim) {
                    return forecastLanding(
                        planner, from, aim, graph.mHazard, initial.mEffects.mSlowFall.mSeconds, true);
                };
                WalkMeshStats checks;
                std::vector<CrossingPlan> banks;
                for (auto& side :
                    findWaterDescents(*guides.mGround, dry, initial.mStart, planner.mEnd, guides.mRoute, probe, checks))
                {
                    auto plan = descentPlan(side, true);
                    auto rejection = WalkBlockage::Type::None;
                    if (assess(planner.mPlayer, plan, rejection))
                        banks.push_back(std::move(plan));
                    else
                        ++stats.mRejected;
                }
                stats.mLimited |= checks.mLimited;
                Log(Debug::Info) << std::dec << "[a11y] autowalk water descent checked=" << checks.mChecked
                                 << " forecasts=" << checks.mSteps << " landings=" << checks.mLandings
                                 << " corrections=" << checks.mCorrections << " paths=" << checks.mPaths
                                 << " connected=" << banks.size() << " limited=" << checks.mLimited;
                std::vector<CrossingPlan> terraces;
                if (banks.empty()
                    && initial.mStart.z() - planner.mEnd.z() > 2 * land.mHalf.z() + 2 * MWPhysics::sStepSizeDown)
                {
                    WalkMeshStats lower;
                    unsigned unstable = 0;
                    const auto dryProbe = [&](const auto& from, auto& aim) {
                        return dryLanding(planner, from, aim, graph.mHazard, initial.mEffects.mSlowFall, unstable);
                    };
                    auto chain = findLowerBank(
                        *guides.mGround, dry, initial.mStart, planner.mEnd, guides.mRoute, probe, dryProbe, lower);
                    float priorDamage = 0.f;
                    auto from = initial.mStart;
                    for (auto& side : chain)
                    {
                        const bool last = &side == &chain.back();
                        auto plan = descentPlan(side, last);
                        plan.mStart = from;
                        auto rejection = WalkBlockage::Type::None;
                        if (!assess(planner.mPlayer, plan, rejection, 0.f, priorDamage))
                        {
                            terraces.clear();
                            ++stats.mRejected;
                            break;
                        }
                        from = plan.mPath.front();
                        priorDamage += std::max(plan.mDamage, side.mLanding.mDamage);
                        terraces.push_back(std::move(plan));
                    }
                    stats.mLimited |= lower.mLimited;
                    Log(Debug::Info) << std::dec << "[a11y] autowalk lower bank checked=" << lower.mChecked
                                     << " banks=" << lower.mTargets << " forecasts=" << lower.mSteps
                                     << " landings=" << lower.mLandings << " joined=" << lower.mJoined
                                     << " unstable=" << unstable << " corridors=" << lower.mPaths
                                     << " corrections=" << lower.mCorrections << " drops=" << terraces.size()
                                     << " limited=" << lower.mLimited;
                }
                if (!banks.empty() || !terraces.empty())
                {
                    graph.mTerraces = terraces;
                    journey = findJourney(graph, initial.mStart, planner.mEnd, false, 384, stats, banks);
                    graph.mTerraces = {};
                }
            }
            if (stats.mRefresh)
            {
                failure = WalkBlockage::Type::NavigationChanged;
                return std::nullopt;
            }
            if (!journey.empty())
            {
                auto plan = initial;
                firstLeg(journey, plan);
                plan.mFromSearch = true;
                if (plan.mPath.empty())
                    return plan;
                if (journey.back().mSwimming)
                {
                    const bool throughWater = !passage.mPath.empty();
                    if (!throughWater)
                    {
                        const auto end = planner.diveTo(journey.back().mPoint, Planner::Dive::Diagonal);
                        if (!end)
                            return std::nullopt;
                        passage.mPath.push_back(*end);
                    }
                    const auto appendDive = [&](CrossingPlan& leg) {
                        leg.mDepth = planner.mDepth;
                        leg.mDiveTurns = passage.mPath.size() - 1;
                        leg.mPassage = throughWater;
                        leg.mPath.insert(leg.mPath.end(), passage.mPath.begin(), passage.mPath.end());
                    };
                    if (plan.mPath.back() == journey.back().mPoint)
                        appendDive(plan);
                    else
                    {
                        // Do not invite a one-way drop onto a lower terrace
                        // when the subsequent dive already fails the breath
                        // check. Include the approach in the spell countdown,
                        // but leave the second decision for the actual landing.
                        auto dive = initial;
                        for (const auto& step : journey)
                        {
                            if (const auto& crossing = step.mCrossing)
                            {
                                dive.mPath.insert(
                                    dive.mPath.end(), crossing->mApproach.begin(), crossing->mApproach.end());
                                dive.mPath.insert(dive.mPath.end(), crossing->mPath.begin(), crossing->mPath.end());
                            }
                            else
                                dive.mPath.push_back(step.mPoint);
                        }
                        appendDive(dive);
                        if (!assess(planner.mPlayer, dive, failure))
                            return std::nullopt;
                    }
                }
                if (checkLeg(planner, plan, failure))
                    return plan;
            }
            if (!offered)
                if (auto descent = dryDescent())
                    return descent;
            stats.mLimited |= guides.mGroundLimited;
            if (failure == WalkBlockage::Type::None)
                failure = stats.failure(
                    initial.mStart, planner.mEnd, 2 * land.mHalf.z(), initial.mResume, planner.mDepth > 0.f);
            return std::nullopt;
        }
    }

    WalkBlockage::Type reassessTakeoff(const MWWorld::Ptr& player, CrossingPlan& plan, bool& revised)
    {
        using Reason = WalkBlockage::Type;
        // The driver has consumed the approach. Time spent waiting or going
        // around an obstacle cannot shorten the flight or swim ahead.
        const auto original = plan.mEffects;
        const float seconds = plan.mSeconds;
        const float descent = plan.mDescentSeconds;
        const float damage = plan.mDamage;
        plan.mStart = player.getRefData().getPosition().asVec3();
        plan.mEffects = crossingEffects(player);
        Reason failure = Reason::Changed;
        const bool safe = assess(player, plan, failure, 0.f, plan.mFurther.mDamage);
        revised = plan.mDamage > damage
            || original.lostProtection(plan.mEffects, seconds, descent, plan.mSeconds, plan.mDescentSeconds);
        Log(Debug::Info) << "[a11y] autowalk takeoff assessment seconds=" << plan.mSeconds
                         << " descent=" << plan.mDescentSeconds << " slowfall=" << plan.mEffects.mSlowFall.mSeconds
                         << " flight=" << plan.mEffects.mLevitate.mSeconds
                         << " breathing=" << plan.mEffects.mWaterBreathing.mSeconds
                         << " damage=" << plan.mDamage << " revised=" << revised << " viable=" << safe;
        return safe ? Reason::None : failure;
    }

    std::optional<CrossingPlan> planJourney(const MWWorld::Ptr& player, const osg::Vec3f& goal, bool submerged,
        const WalkReach& reachable, const CrossingPlan* offered, WalkBlockage::Type& failure, WalkGuides guides,
        const osg::BoundingBox& bounds)
    {
        const auto began = std::chrono::steady_clock::now();
        auto& world = *MWBase::Environment::get().getWorld();
        const auto* nav = world.getNavigator();
        const auto start = player.getRefData().getPosition().asVec3();
        JourneyStats stats;
        failure = WalkBlockage::Type::None;
        const auto run = [&]() -> std::optional<CrossingPlan> {
            if (!nav || !nav->getNavMesh(world.getPathfindingAgentBounds(player)) || !world.getRayCasting()
                || !player.isInCell())
            {
                failure = WalkBlockage::Type::NoNavigation;
                return std::nullopt;
            }
            auto land = walkSurface(world, player);
            CrossingPlan plan;
            plan.mStart = start;
            plan.mGoal = goal;
            plan.mCell = player.getCell();
            plan.mEffects = crossingEffects(player);
            plan.mResume = world.isSwimming(player);
            if (plan.mResume ? (world.isSubmerged(player) || !land.mDeepWater(start))
                             : (!world.isOnGround(player) && !world.isFlying(player)))
            {
                failure = WalkBlockage::Type::NoFooting;
                return std::nullopt;
            }
            Planner planner{ world, player, land, reachable, goal, 0.f, std::max(land.mHalf.x(), land.mHalf.y()) };
            planner.mBounds = bounds;
            // Each graph edge samples support several times. Use the same
            // loaded-cell snapshot for the floor and the swim channel.
            const float depth = 2 * world.getHalfExtents(player, true).z()
                * world.getStore().get<ESM::GameSetting>().find("fSwimHeightScale")->mValue.getFloat();
            land.mDeepWater = [&planner, depth](const osg::Vec3f& p) {
                const auto level = planner.waterInScene(p);
                return level && p.z() + depth < *level + 10.f;
            };
            if (submerged)
            {
                const auto level = planner.waterInScene(goal);
                if (plan.mEffects.mWaterWalking.active())
                {
                    failure = WalkBlockage::Type::CannotDive;
                    return std::nullopt;
                }
                if (!level)
                {
                    failure = WalkBlockage::Type::NoConnection;
                    return std::nullopt;
                }
                planner.mDepth = *level - goal.z();
                planner.mEnd.z() = *level - 2 * land.mHalf.z();
            }
            return search(planner, plan, offered, stats, failure, guides);
        };
        auto plan = run();
        if (plan)
            failure = WalkBlockage::Type::None;
        else if (failure == WalkBlockage::Type::None)
            failure = WalkBlockage::Type::Changed;
        const auto elapsed
            = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began);
        const auto& actor = player.getClass().getNpcStats(player);
        const auto effects = crossingEffects(player);
        const bool refresh = failure == WalkBlockage::Type::NavigationChanged;
        const char* result = refresh ? "refresh" : !plan ? "refused" : plan->mPath.empty() ? "walk" : "offer";
        Log(Debug::Info) << std::dec << "[a11y] autowalk decision result=" << result << " reason="
                         << (refresh       ? "meshChanged"
                                    : plan ? "none"
                                           : walkFailureKey(failure))
                         << " start=" << start.x() << "," << start.y() << "," << start.z() << " goal=" << goal.x()
                         << "," << goal.y() << "," << goal.z() << " health=" << actor.getHealth().getCurrent()
                         << " fatigue=" << actor.getFatigue().getCurrent()
                         << " breath=" << actor.getTimeToStartDrowning() << " slowfall=" << effects.mSlowFall.mMagnitude
                         << " slowfallSeconds=" << (effects.mSlowFall.active() ? effects.mSlowFall.mSeconds : 0.f)
                         << " waterWalking=" << effects.mWaterWalking.active()
                         << " waterBreathing=" << effects.mWaterBreathing.active()
                         << " levitating=" << effects.mLevitate.active() << " expanded=" << stats.mExpanded
                         << " risers=" << stats.mRisers << " expandedWater=" << stats.mExpandedWater
                         << " fineSteps=" << stats.mFineSteps << " seams=" << stats.mSeams
                         << " approachNodes=" << stats.mApproachNodes << " approachBlocked=" << stats.mApproachBlocked
                         << " corridors=" << stats.mCorridors.size() << " channels=" << stats.mChannels
                         << " jumpSpeed=" << player.getClass().getJump(player) << " takeoffs=" << stats.mTakeoffs
                         << " landings=" << stats.mLandings << " wetLandings=" << stats.mWaterLandings
                         << " missedApproaches=" << stats.mMissedApproaches
                         << " deflectedApproaches=" << stats.mDeflectedApproaches
                         << " probedWalkEnd=" << stats.mProbedWalkEnd << " departures=" << stats.mDepartures
                         << " waterDepartures=" << stats.mWaterDepartures << " guided=" << stats.mGuided
                         << " closest=" << (stats.mExpanded ? stats.mClosest : -1.f)
                         << " nearest=" << stats.mNearest.x() << "," << stats.mNearest.y() << "," << stats.mNearest.z()
                         << " nearestSwimming=" << stats.mNearestSwimming << " blocked=" << stats.mBlocked
                         << " noSupport=" << stats.mNoSupport << " steep=" << stats.mTooSteep
                         << " waterBlocked=" << stats.mWaterBlocked << " clearance=" << stats.mClearance
                         << " rejected=" << stats.mRejected << " launches=" << stats.mLaunches
                         << " entries=" << stats.mEntries << " exits=" << stats.mExits << " hazards=" << stats.mHazards
                         << " hazardChecks=" << stats.mHazardChecks << " fields=" << stats.mFields
                         << " blockedDrops=" << stats.mBlockedDrops << " diveBlocked=" << stats.mDiveBlocked
                         << " diveOutOfReach=" << stats.mDiveOutOfReach << " bankProbes=" << stats.mBankProbes
                         << " bankAdjustments=" << stats.mBankAdjustments << " bankSteps=" << stats.mBankSteps
                         << " diveOrigins=" << stats.mDiveOrigins << " diveExpanded=" << stats.mDiveExpanded
                         << " diveObstacles=" << stats.mDiveObstacles << " diveClosest=" << stats.mDiveClosest
                         << " diveLimited=" << stats.mDiveLimited << " diveTurns=" << (plan ? plan->mDiveTurns : 0)
                         << " diveDistance=" << (plan ? plan->diveDistance() : 0.f)
                         << " swimSpeed=" << swimSpeed(player) << " limited=" << stats.mLimited
                         << " graph=" << (plan && plan->mFromSearch) << " recheck=" << bool(offered)
                         << " ms=" << elapsed.count();
        if (!plan && !refresh)
        {
            for (const auto& route : stats.mCorridors)
                Log(Debug::Info) << "[a11y] autowalk corridor result=" << route.mResult << " from=" << route.mFrom.x()
                                 << "," << route.mFrom.y() << "," << route.mFrom.z() << " end=" << route.mEnd.x() << ","
                                 << route.mEnd.y() << "," << route.mEnd.z() << " last=" << route.mLast.x() << ","
                                 << route.mLast.y() << "," << route.mLast.z() << " next=" << route.mNext.x() << ","
                                 << route.mNext.y() << "," << route.mNext.z();
        }
        return plan;
    }
}
